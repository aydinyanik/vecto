#include "vecto/core/graph_shader.hpp"
#include "vecto/core/surface_material.hpp"
#include "vecto/core/surface_material_graphs.hpp"
#include "../evaluation/dependency_index.hpp"
#include <unordered_set>
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/material_object.hpp"
#include "vecto/core/material_object_surface.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/texture_sequence.hpp"
#include <algorithm>
#include <numbers>
#include <cmath>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
bool material_texture_image_supported(const ImageIntent& image) noexcept {
  if(image.gltf || image.video || image.layer || !image.pass.empty() || !image.original)return false;
  const auto& b=image.original->bytes;
  return (b.size()>=8 && b[0]==137 && b[1]==80 && b[2]==78 && b[3]==71 && b[4]==13 && b[5]==10 && b[6]==26 && b[7]==10) ||
         (b.size()>=3 && b[0]==255 && b[1]==216 && b[2]==255);
}
SurfaceValues fallback_surface_material(bool double_sided) {
  SurfaceValues result;
  result.base_color={.72f,.72f,.72f,1};
  result.metallic=0;
  result.roughness=1;
  result.double_sided=double_sided;
  return result;
}
SurfaceValues new_surface_material() {
  SurfaceValues result;
  result.base_color={.6f,.6f,.6f,1};
  result.metallic=0;
  result.roughness=.1f;
  return result;
}
const NodeGraphTag* SurfaceMaterialFamily::graph(const Uuid& material) const noexcept {
  const auto* item=find(material);
  return item && item->graph ? &*item->graph : nullptr;
}
NodeGraphTag* SurfaceMaterialFamily::mutable_graph(const Uuid& material) {
  if(!graph(material)) return nullptr;
  auto& items=document_.surface_materials_.write().items;
  const auto it=std::ranges::find(items,material,&SurfaceMaterial::id);
  return &*it->graph;
}
bool SurfaceMaterialFamily::set_graph(const Uuid& material, NodeGraphTag replacement) {
  const auto* current=graph(material);
  if(!current||current->id!=replacement.id||!valid_material_graph(replacement)) return false;
  if(*current==replacement) return true;
  *mutable_graph(material)=std::move(replacement);
  // Wiring and node edits change what every surface using the Material draws.
  document_.mark_changed(users(material),false);
  return true;
}
bool SurfaceMaterialFamily::set_graph_texture_source(const Uuid& material,const Uuid& node,GraphTextureSource source) {
  using S=GraphTextureSourceKind;
  auto* target=mutable_graph(material);
  if(!target)return false;
  const auto found=std::ranges::find(target->nodes,node,&PropertyGraphNode::id);
  if(found==target->nodes.end() || !graph_shader_texture(found->kind))return false;
  const bool image=found->kind==PropertyGraphNodeKind::shader_image_texture;
  switch(source.kind) {
    case S::none:source={};break;
    case S::image: {
      const auto* resource=document_.raster.find_image(source.target);
      if(!image || !resource || !material_texture_image_supported(*resource))return false;
      break;
    }
    case S::artboard:if(image || !document_.find_artboard(source.target))return false;break;
    case S::group: {
      const auto& b=source.bounds;
      if(image || !document_.find_group(source.target) || b.empty() || !std::isfinite(b.x) || !std::isfinite(b.y) ||
         !std::isfinite(b.width) || !std::isfinite(b.height))return false;
      break;
    }
    case S::material_channel:if(image || !is_material(document_,source.target) || source.channel.empty())return false;break;
    case S::imported: {
      // A texture embedded in an imported glTF file (Image Texture only).
      const auto* resource=document_.raster.find_image(source.target);
      if(!image || !resource || !resource->gltf_source || source.texture>=resource->gltf_source->textures.size())return false;
      break;
    }
  }
  if(source.kind!=S::group)source.bounds={};
  if(source.kind!=S::material_channel)source.channel.clear();
  if(source.kind!=S::imported)source.texture=0;
  const auto previous=found->texture_source;
  if(previous==source)return true;
  found->texture_source=std::move(source);
  if(material_artwork_cycle(document_)){found->texture_source=previous;return false;}
  // A new file shows itself: its frame range starts as its own number (texture_sequence.hpp).
  if(found->texture_source.kind==S::image && previous.target!=found->texture_source.target) {
    const auto* resource=document_.raster.find_image(found->texture_source.target);
    const auto file=resource?reference_file_path(resource->locator).filename():std::filesystem::path{};
    const auto text=file.u8string();
    const auto name=texture_sequence_name(std::string(text.begin(),text.end()));
    const auto number=std::int64_t(name?name->number:0);
    (void)set_graph_shader_value(*found,kShaderFrameStart,number);
    (void)set_graph_shader_value(*found,kShaderFrameEnd,number);
  }
  // A source change adds or removes dependency edges: structural for every user.
  document_.mark_changed(users(material),true);
  return true;
}
const DocumentSurfaceMaterials& SurfaceMaterialFamily::all() const noexcept {
  return document_.surface_materials_.get();
}
const SurfaceMaterial* SurfaceMaterialFamily::find(const Uuid& id) const noexcept {
  const auto& items=all().items;
  const auto it=std::ranges::find(items,id,&SurfaceMaterial::id);
  return it==items.end()?nullptr:&*it;
}
const SurfaceMaterialTag* SurfaceMaterialFamily::find_tag(const Uuid& id) const noexcept {
  const auto& tags=all().tags;
  const auto it=std::ranges::find(tags,id,&SurfaceMaterialTag::id);
  return it==tags.end()?nullptr:&*it;
}
bool remove_unused_texture_images(Document& document) {
  std::unordered_set<Uuid> used;
  for(const auto& material:document.surface_materials.all().items) {
    if(material.graph)for(const auto& node:material.graph->nodes)
      if(node.texture_source.kind==GraphTextureSourceKind::image)used.insert(node.texture_source.target);
  }
  std::vector<Uuid> unused;
  for(const auto& image:document.raster.images())
    if(image.material_texture && !used.contains(image.id))unused.push_back(image.id);
  return !unused.empty() && document.erase_nodes(unused);
}
bool material_artwork_cycle(const Document& document) {
  // Material consumers: glTF references and 3D primitives (their tags' artwork reads).
  std::vector<Uuid> consumers;
  for(const auto& image:document.raster.images())if(image.gltf)consumers.push_back(image.id);
  for(const auto& primitive:document.primitives())
    if(primitive.kind==PrimitiveKind::parametric_3d)consumers.push_back(primitive.id);
  for(const auto& consumer:consumers) {
    for(const auto& source:node_dependencies(document,consumer)) {
      if(!document.find_artboard(source) && !document.find_group(source) && !is_material(document,source))continue;
      std::vector<Uuid> pending{source};std::unordered_set<Uuid> seen;
      while(!pending.empty()) {
        const auto id=pending.back();pending.pop_back();
        if(id==consumer)return true;
        if(!seen.insert(id).second)continue;
        if(const auto* board=document.find_artboard(id))
          pending.insert(pending.end(),board->children.begin(),board->children.end());
        if(const auto* children=document.children_of(id))pending.insert(pending.end(),children->begin(),children->end());
        if(const auto* group=document.find_group(id);group && group->gltf_proxy)pending.push_back(group->gltf_proxy->reference);
        const auto dependencies=node_dependencies(document,id);
        pending.insert(pending.end(),dependencies.begin(),dependencies.end());
      }
    }
  }
  return false;
}
SurfaceMaterialTag* SurfaceMaterialFamily::mutable_tag(const Uuid& id) {
  for(auto& tag:document_.surface_materials_->tags)if(tag.id==id)return &tag;
  return nullptr;
}
bool SurfaceMaterialFamily::set_fields(const Uuid& id,std::vector<FieldAssignment> fields) {
  auto* tag=mutable_tag(id);if(!tag)return false;
  tag->fields=std::move(fields);document_.mark_changed({tag->owner},true);return true;
}
// The tag owner and every glTF reference whose proxies the tag reaches (owner is the proxy,
// the reference or an ancestor). Mapping rows resolve into the evaluated glTF frame (and its
// Field map), so their edits must re-evaluate the reference, not only repaint the owner.
static std::vector<Uuid> mapping_consumers(const Document& document,const Uuid& owner) {
  std::vector<Uuid> result{owner};
  for(const auto& group:document.groups())if(group.gltf_proxy && std::ranges::find(result,group.gltf_proxy->reference)==result.end())
    for(std::optional<Uuid> at{group.id};at;at=document.parent_of(*at))if(*at==owner) {result.push_back(group.gltf_proxy->reference);break;}
  return result;
}
bool SurfaceMaterialFamily::set_mapping_field(const Uuid& id,unsigned field,double value) {
  if(field>=8 || !std::isfinite(value) || std::abs(value)>1000000)return false;
  for(auto& tag:document_.surface_materials_->tags)if(tag.id==id) {
    auto m=tag.mapping;
    if((field==0 || field>=6) && std::floor(value)!=value)return false;
    switch(field) {
      case 0:m.uv=int(value);break;
      case 1:case 2:m.offset[field-1]=value;break;
      case 3:case 4:m.scale[field-3]=value;break;
      case 5:m.rotation=value;break;
      case 6:m.wrap_u=int(value);break;
      case 7:m.wrap_v=int(value);break;
      default:return false;
    }
    if(!valid_gltf_mapping(m))return false;
    tag.mapping=m;document_.mark_changed(mapping_consumers(document_,tag.owner),false);return true;
  }
  return false;
}
bool SurfaceMaterialFamily::rename(const Uuid& id,std::string name) {
  if(name.empty())return false;
  for(auto& item:document_.surface_materials_->items)if(item.id==id) {
    item.name=std::move(name);document_.mark_paint_changed({});return true;
  }
  return false;
}
std::vector<Uuid> SurfaceMaterialFamily::users(const Uuid& id) const {
  std::vector<Uuid> result;
  for(const auto& group:document_.groups()) {
    if(!group.gltf_proxy)continue;
    const auto& proxy=*group.gltf_proxy;
    const auto* image=document_.raster.find_image(proxy.reference);
    if(!image || !image->gltf_source || image->digest!=proxy.revision)continue;
    const auto& source=*image->gltf_source;
    if(proxy.node>=source.nodes.size() || !source.nodes[proxy.node].mesh)continue;
    const auto& primitives=source.meshes[*source.nodes[proxy.node].mesh].primitives;
    for(std::size_t primitive=0;primitive<primitives.size();++primitive)
      if(resolve(group.id,{proxy.reference,proxy.revision,proxy.node,primitive},false).material==id) {
        result.push_back(group.id);break;
      }
  }
  for(const auto& primitive:document_.primitives())
    if(primitive.kind==PrimitiveKind::parametric_3d && resolve_object(primitive.id).material==id)
      result.push_back(primitive.id);
  return result;
}
Uuid SurfaceMaterialFamily::create(SurfaceMaterial item) {
  if(item.id.empty())item.id=make_uuid_v7();
  if(!is_uuid_v7(item.id.text()) || item.name.empty() || find(item.id) || find_tag(item.id) ||
     document_.contains_node(item.id))return {};
  if(!item.reference.empty()) {
    const auto* image=document_.raster.find_image(item.reference);
    if(!image || !image->gltf_source || image->digest!=item.source_revision ||
       item.source_index>=image->gltf_source->materials.size())return {};
    // An imported Material starts as the graph its file describes (shader-graph.md 4.6).
    if(!item.graph)item.graph=imported_material_graph(*image->gltf_source,item.source_index,item.reference);
  }
  if(!item.graph || !valid_material_graph(*item.graph))return {};
  const auto id=item.id;
  document_.surface_materials_->items.push_back(std::move(item));
  document_.mark_paint_changed({});
  return id;
}
Uuid SurfaceMaterialFamily::assign(SurfaceMaterialTag tag) {
  if(!document_.contains_node(tag.owner) || (!tag.material.empty() && !material_link_target(document_,tag.material)))return {};
  if(tag.slot) {
    const auto* group=document_.find_group(tag.owner);
    if(!group || !group->gltf_proxy)return {};
    const auto& proxy=*group->gltf_proxy;
    const auto& slot=*tag.slot;
    const auto* image=document_.raster.find_image(slot.reference);
    if(proxy.reference!=slot.reference || proxy.revision!=slot.revision || proxy.node!=slot.node ||
       !image || !image->gltf_source || image->digest!=slot.revision)return {};
    const auto& source=*image->gltf_source;
    if(slot.node>=source.nodes.size() || !source.nodes[slot.node].mesh)return {};
    const auto mesh=*source.nodes[slot.node].mesh;
    if(mesh>=source.meshes.size() || slot.primitive>=source.meshes[mesh].primitives.size())return {};
  }
  for(auto& existing:document_.surface_materials_->tags)if(existing.owner==tag.owner && existing.slot==tag.slot) {
    existing.material=tag.material;
    document_.mark_changed({tag.owner},true);
    return existing.id;
  }
  if(tag.id.empty())tag.id=make_uuid_v7();
  if(!is_uuid_v7(tag.id.text()) || find_tag(tag.id) || find(tag.id) || document_.contains_node(tag.id))return {};
  const auto id=tag.id,owner=tag.owner;
  document_.surface_materials_->tags.push_back(std::move(tag));
  document_.mark_changed({owner},true);
  return id;
}
bool SurfaceMaterialFamily::rename_tag(const Uuid& id, std::string name) {
  if (name.empty()) return false;
  for (auto& tag : document_.surface_materials_->tags) if (tag.id == id) {
    if (document_.effective_lock(tag.owner, LockScope::full_branch)) return false;
    tag.name = std::move(name);
    document_.mark_paint_changed({tag.owner});
    return true;
  }
  return false;
}
bool SurfaceMaterialFamily::set_enabled(const Uuid& id,bool enabled) {
  for(auto& tag:document_.surface_materials_->tags)if(tag.id==id) {
    if(tag.enabled==enabled)return true;
    tag.enabled=enabled;
    document_.mark_paint_changed({tag.owner});
    return true;
  }
  return false;
}
bool SurfaceMaterialFamily::remove_tag(const Uuid& id) {
  const auto* tag=find_tag(id);
  if(!tag)return false;
  const auto owner=tag->owner;
  std::vector<Uuid> tracks;
  const auto property="surface_material_tag."+id.text()+".";
  for(const auto& track:document_.base_animation_tracks())if(track.owner==owner && track.property.starts_with(property))tracks.push_back(track.id);
  for(const auto& track:tracks)(void)document_.delete_animation_track(track);
  std::erase_if(document_.surface_materials_->tags,[&](const auto& value){return value.id==id;});
  document_.mark_changed({owner},true);
  return true;
}
void SurfaceMaterialFamily::import_assignments(const Uuid& reference,std::span<const Uuid> proxies,bool restore) {
  if(!restore && std::ranges::find(all().imported_references,reference)!=all().imported_references.end())return;
  const auto* image=document_.raster.find_image(reference);
  if(!image || !image->gltf_source)return;
  const auto source=image->gltf_source;
  const auto revision=image->digest;
  std::vector<Uuid> materials(source->materials.size());
  for(std::size_t i=0;i<materials.size();++i) {
    for(const auto& item:all().items)if(item.reference==reference && item.source_revision==revision && item.source_index==i)
      materials[i]=item.id;
    if(materials[i].empty()) {
      SurfaceMaterial item;
      item.name=source->materials[i].name.empty()?"Material "+std::to_string(i+1):source->materials[i].name;
      item.reference=reference;item.source_revision=revision;item.source_index=i;
      materials[i]=create(std::move(item));
    }
  }
  for(std::size_t node=0;node<proxies.size();++node) {
    if(node>=source->nodes.size() || !source->nodes[node].mesh)continue;
    const auto& primitives=source->meshes[*source->nodes[node].mesh].primitives;
    for(std::size_t primitive=0;primitive<primitives.size();++primitive) {
      const auto index=primitives[primitive].material;
      if(!index || *index>=materials.size())continue;
      SurfaceMaterialTag tag;
      tag.owner=proxies[node];tag.material=materials[*index];
      tag.slot=SurfaceSlot{reference,revision,node,primitive};
      // Reconciliation is not Restore Imported Assignments: preserve existing authored tags.
      const auto exists=std::ranges::any_of(all().tags,[&](const auto& t){return t.owner==tag.owner && t.slot==tag.slot;});
      if(restore || !exists)(void)assign(std::move(tag));
    }
  }
  if(std::ranges::find(all().imported_references,reference)==all().imported_references.end())
    document_.surface_materials_->imported_references.push_back(reference);
}
ResolvedSurfaceMaterial SurfaceMaterialFamily::resolve(const Uuid& owner,const SurfaceSlot& slot,bool double_sided) const {
  const auto resolve_tag=[&](const SurfaceMaterialTag& tag)->std::optional<ResolvedSurfaceMaterial> {
    if(!tag.enabled)return {};
    const auto* item=find(tag.material);
    if(!item || !item->graph)return {};
    ResolvedSurfaceMaterial result;
    result.material=item->id;result.tag=tag.id;
    // The surface values and program come from the graph (apply_shader_graph); an imported
    // Material's embedded textures are read from its reference's file.
    result.surface=new_surface_material();
    result.surface.double_sided=double_sided;
    const auto* image=document_.raster.find_image(item->reference);
    if(image && image->gltf_source && image->digest==item->source_revision)result.texture_source=image->gltf_source;
    result.mapping=tag.mapping;
    return result;
  };
  Uuid current=owner;
  while(!current.empty()) {
    if(current==owner)for(const auto& tag:all().tags)
      if(tag.owner==current && tag.slot && *tag.slot==slot)if(auto result=resolve_tag(tag))return *result;
    for(const auto& tag:all().tags)
      if(tag.owner==current && !tag.slot)if(auto result=resolve_tag(tag))return *result;
    current=document_.parent_of(current).value_or(Uuid{});
  }
  return {{},{},fallback_surface_material(double_sided),{},{}};
}
ResolvedSurfaceMaterial SurfaceMaterialFamily::resolve_object(const Uuid& owner) const {
  // No slot matches the empty one, so only All Slots tags apply, own before inherited.
  return resolve(owner,SurfaceSlot{},false);
}
bool surface_material_object(const Document& document,const Uuid& id) {
  const auto* primitive=document.find_primitive(id);
  return primitive && primitive->kind==PrimitiveKind::parametric_3d;
}
}
