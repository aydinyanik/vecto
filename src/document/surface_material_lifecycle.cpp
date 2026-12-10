#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/surface_material.hpp"
#include "vecto/core/material_object_surface.hpp"
#include "vecto/core/surface_material_graphs.hpp"
#include <algorithm>
namespace vecto::core {
namespace {
// Copies a Material of another document with its graph and keys, keeping its identity.
bool copy_material(Document& destination, const Document& source, const Uuid& id) {
  const auto* original = source.surface_materials.find(id);
  if (!original || !original->graph) return false;
  auto copy = *original;
  // The import record only means something beside its glTF reference; without that file the
  // copy is a document Material, as Duplicate makes one.
  const auto* image = copy.reference.empty() ? nullptr : destination.raster.find_image(copy.reference);
  if (!image || !image->gltf_source || image->digest != copy.source_revision) {
    copy.reference = {};
    copy.source_revision.clear();
    copy.source_index = 0;
  }
  if (destination.surface_materials.create(std::move(copy)).empty()) return false;
  for (const auto& track : source.base_animation_tracks()) {
    if (track.owner != id) continue;
    if (!destination.paste_animation_track(track, {id, track.property})) return false;
  }
  return true;
}
}  // namespace
Uuid SurfaceMaterialFamily::duplicate(const Uuid& id) {
  const auto* original=find(id);
  if(!original || !original->graph)return {};
  // The copy is a document Material: it keeps the graph (and its embedded-texture reads) but
  // not the import record, so imports and Reset to Imported never treat it as the original.
  auto copy=*original;copy.id={};copy.name+=" Copy";
  copy.reference={};copy.source_revision.clear();copy.source_index=0;
  std::vector<AnimationTrack> tracks;
  for(const auto& track:document_.base_animation_tracks())if(track.owner==id)tracks.push_back(track);
  const auto created=create(std::move(copy));
  if(!created.empty())for(const auto& track:tracks)if(track.owner==id)
    (void)document_.paste_animation_track(track,{created,track.property});
  return created;
}
bool SurfaceMaterialFamily::erase(const Uuid& id) {
  if(!find(id))return false;
  for(auto& tag:document_.surface_materials_->tags)if(tag.material==id)tag.material={};
  const auto tracks=document_.base_animation_tracks();
  for(const auto& track:tracks)if(track.owner==id)(void)document_.delete_animation_track(track.id);
  std::erase_if(document_.surface_materials_->items,[&](const auto& item){return item.id==id;});
  document_.mark_changed({},true);return true;
}
bool SurfaceMaterialFamily::reset_imported(const Uuid& id) {
  const auto* item=find(id);
  if(!item || item->reference.empty() || !item->graph)return false;
  const auto* image=document_.raster.find_image(item->reference);
  if(!image || !image->gltf_source || image->digest!=item->source_revision ||
     item->source_index>=image->gltf_source->materials.size())return false;
  auto graph=imported_material_graph(*image->gltf_source,item->source_index,item->reference);
  // The rebuilt graph keeps the Material's graph identity; keys on the old nodes go with them.
  graph.id=item->graph->id;
  const auto tracks=document_.base_animation_tracks();
  for(const auto& track:tracks)if(track.owner==id && track.property.starts_with("graph."))
    (void)document_.delete_animation_track(track.id);
  for(auto& value:document_.surface_materials_->items)if(value.id==id) {value.graph=std::move(graph);break;}
  document_.mark_changed(users(id),true);return true;
}
std::vector<SurfaceSlot> SurfaceMaterialFamily::surface_slots(const Uuid& owner) const {
  std::vector<SurfaceSlot> result;
  const auto* group=document_.find_group(owner);
  if(!group || !group->gltf_proxy)return result;
  const auto& p=*group->gltf_proxy;
  const auto* image=document_.raster.find_image(p.reference);
  if(!image || !image->gltf_source || image->digest!=p.revision)return result;
  const auto& source=*image->gltf_source;
  if(p.node>=source.nodes.size() || !source.nodes[p.node].mesh)return result;
  const auto mesh=*source.nodes[p.node].mesh;
  if(mesh>=source.meshes.size())return result;
  for(std::size_t i=0;i<source.meshes[mesh].primitives.size();++i)
    result.push_back({p.reference,p.revision,p.node,i});
  return result;
}
bool SurfaceMaterialFamily::edit_tag(const Uuid& id,const Uuid& material,std::optional<SurfaceSlot> slot) {
  const auto* tag=find_tag(id);
  if(!tag || (!material.empty() && !material_link_target(document_,material)))return false;
  const auto available=surface_slots(tag->owner);
  if(slot && std::ranges::find(available,*slot)==available.end())return false;
  for(const auto& other:all().tags)if(other.id!=id && other.owner==tag->owner && other.slot==slot)return false;
  for(auto& value:document_.surface_materials_->tags)if(value.id==id) {
    value.material=material;value.slot=std::move(slot);document_.mark_changed({value.owner},true);return true;
  }
  return false;
}
bool SurfaceMaterialFamily::copy_tags(const Document& source,const std::unordered_map<std::string,Uuid>& nodes) {
  const auto mapped=[&](const Uuid& id) {const auto it=nodes.find(id.text());return it==nodes.end()?id:it->second;};
  for(const auto& original:source.surface_materials.all().tags) {
    if(!nodes.contains(original.owner.text()))continue;
    // A copy into another document (paste, a library asset) brings the tag's Material along
    // under its own identity, so a second copy links the Material the first one brought.
    if (!original.material.empty() && !material_link_target(document_, original.material) &&
        !copy_material(document_, source, original.material)) return false;
    auto tag=original;tag.id=make_uuid_v7();tag.owner=mapped(tag.owner);
    if(tag.slot)tag.slot->reference=mapped(tag.slot->reference);
    std::unordered_map<std::string,Uuid> ids{{original.id.text(),tag.id}};
    for(auto& layer:tag.fields) {
      const auto old=layer.id;layer.id=make_uuid_v7();ids.emplace(old.text(),layer.id);
      layer.field_id=mapped(layer.field_id);
      for(auto& point:layer.remap) {const auto previous=point.id;point.id=make_uuid_v7();ids.emplace(previous.text(),point.id);}
      for(auto& target:layer.target_properties)if(const auto pos=target.find(original.id.text());pos!=std::string::npos)target.replace(pos,36,tag.id.text());
    }
    for(auto& layer:tag.fields)if(layer.parent_id)layer.parent_id=ids.at(layer.parent_id->text());
    const auto owner=tag.owner;
    if(assign(std::move(tag)).empty())return false;
    const auto prefix="surface_material_tag."+original.id.text()+".";
    for(const auto& track:source.base_animation_tracks())if(track.owner==original.owner && track.property.starts_with(prefix)) {
      auto property=track.property;
      for(const auto& [old,id]:ids)if(const auto at=property.find(old);at!=std::string::npos)property.replace(at,old.size(),id.text());
      if(!document_.paste_animation_track(track,{owner,property}))return false;
    }
  }
  return true;
}
void SurfaceMaterialFamily::advance_revision(const Uuid& reference,const std::string& revision) {
  for(auto& item:document_.surface_materials_->items)if(item.reference==reference)item.source_revision=revision;
  for(auto& tag:document_.surface_materials_->tags)if(tag.slot && tag.slot->reference==reference)tag.slot->revision=revision;
  document_.mark_paint_changed({});
}
}
