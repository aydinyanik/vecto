#include "vecto/core/graph_shader.hpp"
#include "vecto/core/material_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/material_object.hpp"
#include "vecto/core/surface_material_graphs.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/constraint_commands.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/image_commands.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/texture_sequence.hpp"
#include <algorithm>
#include "vecto/core/published_frame.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/property_graph_node_kind.hpp"
namespace vecto::core {
namespace {
ActionResult missing() {return {false,"Material or tag is missing, locked, or has an invalid Surface target. Choose an existing Material and a free slot on this proxy, or All Slots."};}
// A Material texture file for `prepared`: the existing texture image with the same content and
// storage (and file, when linked) is reused, so a file used by several Materials or dropped
// twice is stored once; otherwise a new hidden texture image.
Uuid texture_image(Document& doc,const ImageIntent& prepared,const Uuid& artboard) {
  for(const auto& image:doc.raster.images())
    if(image.material_texture && image.digest==prepared.digest && image.embedded==prepared.embedded &&
       (image.embedded || image.locator==prepared.locator) && image.input_space==prepared.input_space &&
       image.alpha==prepared.alpha)return image.id;
  auto image=prepared;
  image.id={};image.parent.reset();image.children.clear();image.visibility=Visibility::off;image.material_texture=true;
  return doc.raster.create_image({artboard,{},0},std::move(image));
}
// The document Material a tag links for `material`: itself, or, for a 2D Material object, a
// new document Material whose graph reads its channels (shader-graph.md 4.7). Empty when it is
// neither, or for an empty link.
Uuid document_material(Document& doc,const Uuid& material) {
  if(material.empty() || doc.surface_materials.find(material))return material;
  auto graph=material_object_graph(doc,material);
  if(!graph)return {};
  SurfaceMaterial value;
  value.name=graph->name;
  value.graph=std::move(*graph);
  return doc.surface_materials.create(std::move(value));
}
bool editable(const Document& doc,const Uuid& owner) {
  return doc.contains_node(owner) && !doc.effective_lock(owner,LockScope::full_branch);
}
}
ActionResult MaterialCommands::change(std::string label,const std::function<ActionResult(Document&)>& edit) {
  if(!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return {false,"Open a document and finish the current edit before editing Materials"};
  auto candidate=editor_.session_.document;
  const auto result=edit(candidate);
  if(!result.ok)return result;
  (void)remove_unused_texture_images(candidate);
  if(material_artwork_cycle(candidate))return {false,"Artwork texture or Material would create a dependency cycle; choose artwork or a Material that does not read this GLTF, directly or through references."};
  if(candidate==editor_.session_.document)return {true,{}};
  return editor_.structural_action(std::move(label),[&]{editor_.session_.document=std::move(candidate);return true;});
}
ActionResult MaterialCommands::set_output_size(const std::vector<Uuid>& materials, std::uint32_t size) {
  if(!valid_material_output_size(size))return {false,"Output Size is 256, 512, 1024, 2048, 4096 or 8192 pixels"};
  if(materials.empty())return {false,"Select a Material to set its Output Size"};
  return change("Material Output Size",[&](Document& doc) {
    for(const auto& id:materials) {
      const auto* primitive=is_material(doc,id) && editable(doc,id) ? doc.find_primitive(id) : nullptr;
      if(!primitive)return ActionResult{false,"Output Size needs unlocked Material objects"};
      if(primitive->material_output_size==size)continue;
      auto replacement=*primitive;
      replacement.material_output_size=size;
      if(!doc.replace_primitive(id,std::move(replacement)))return ActionResult{false,"Unable to change Output Size"};
    }
    return ActionResult{true,{}};
  });
}
ActionResult MaterialCommands::set_preview_size(const std::vector<Uuid>& materials, std::uint32_t size) {
  if(!valid_material_preview_size(size))return {false,"Preview Size is 1024, 2048 or 4096 pixels, or 0 for the Output Size"};
  if(materials.empty())return {false,"Select a Material to set its Preview Size"};
  return change("Material Preview Size",[&](Document& doc) {
    for(const auto& id:materials) {
      const auto* primitive=is_material(doc,id) && editable(doc,id) ? doc.find_primitive(id) : nullptr;
      if(!primitive)return ActionResult{false,"Preview Size needs unlocked Material objects"};
      if(primitive->material_preview_size==size)continue;
      auto replacement=*primitive;
      replacement.material_preview_size=size;
      if(!doc.replace_primitive(id,std::move(replacement)))return ActionResult{false,"Unable to change Preview Size"};
    }
    return ActionResult{true,{}};
  });
}
void MaterialCommands::inspect_materials(std::vector<Uuid> ids) {inspected_=std::move(ids);}
const std::vector<Uuid>& MaterialCommands::inspected_materials() const noexcept {return inspected_;}
void MaterialCommands::select(const Uuid& id) {
  // The object selection stays: Attributes shows the inspected Material over it, and
  // Apply puts the Material on those objects.
  (void)editor_.constraints.select_tags({});
  selected_=id;++selection_generation_;
}
ActionResult MaterialCommands::set_graph_texture(const Uuid& material,const Uuid& node,GraphTextureSource source,
    const ImageIntent* prepared) {
  if(prepared && (!valid_image(*prepared) || !prepared->original || prepared->original->bytes.empty() ||
      !material_texture_image_supported(*prepared) ||
      !editor_.images.can_retain_sources({*prepared})))return {false,"Texture image is invalid or exceeds the retained source budget"};
  if(source.kind==GraphTextureSourceKind::group) {
    (void)editor_.evaluation.evaluator();
    const auto& proxies=editor_.frame.scene().manipulation_proxies;
    const auto found=std::ranges::find(proxies,source.target,&ManipulationProxy::owner);
    if(found==proxies.end() || found->empty_parent || found->local_bounds.empty())
      return {false,"Group has no evaluated artwork bounds; add artwork and evaluate before assigning."};
    source.bounds=found->local_bounds;
  }
  return change("Set Texture Source",[&](Document& doc) {
    if(!doc.surface_materials.graph(material))return missing();
    if(prepared) {
      if(doc.artboards().empty())return missing();
      source.kind=GraphTextureSourceKind::image;
      source.target=texture_image(doc,*prepared,editor_.session_.active_artboard_id);
      if(source.target.empty())return missing();
    }
    if(!doc.surface_materials.set_graph_texture_source(material,node,source))
      return ActionResult{false,"Texture source is missing, of the wrong kind for this node, or would create an artwork dependency cycle; nothing changed."};
    return ActionResult{true,{}};
  });
}
namespace {
// The texture node driving Surface Output input `port` directly, or through a Normal Map's
// Color for the Normal socket; null when none.
const PropertyGraphNode* surface_texture_driver(const NodeGraphTag& graph,const PropertyGraphNode& output,std::size_t port) {
  const auto node_of=[&](const std::optional<Uuid>& id)->const PropertyGraphNode* {
    if(!id)return nullptr;
    const auto found=std::ranges::find(graph.nodes,*id,&PropertyGraphNode::id);
    return found==graph.nodes.end()?nullptr:&*found;
  };
  const auto* driver=port<output.inputs.size()?node_of(output.inputs[port]):nullptr;
  if(driver && driver->kind==PropertyGraphNodeKind::shader_normal_map) {
    const auto color=graph_property_port(*driver,"shader.normal_color");
    driver=color<driver->inputs.size()?node_of(driver->inputs[color]):nullptr;
  }
  return driver && graph_shader_texture(driver->kind)?driver:nullptr;
}
PropertyGraphNode& add_shader_node(NodeGraphTag& graph,std::string_view type,Point position) {
  PropertyGraphNode node;
  node.id=make_uuid_v7();
  node.position=position;
  (void)configure_graph_shader(node,type);
  graph.nodes.push_back(std::move(node));
  return graph.nodes.back();
}
void set_choice(PropertyGraphNode& node,std::string_view property,std::string value) {
  const auto port=graph_property_port(node,property)-graph_native_input_count(node);
  if(port<node.native_values.size())node.native_values[port]=std::move(value);
}
}  // namespace
ActionResult MaterialCommands::set_surface_texture(const std::vector<Uuid>& materials,std::string_view input,
    GraphTextureSource source,const ImageIntent* prepared,std::vector<Uuid>* created) {
  if(materials.empty() || materials.size()>512)return {false,"Choose Materials"};
  const bool normal=input==kShaderNormalSocket;
  const bool color_input=input==kShaderBaseColor || input==kShaderEmission;
  if(prepared && (!valid_image(*prepared) || !prepared->original || prepared->original->bytes.empty() ||
      !material_texture_image_supported(*prepared) ||
      !editor_.images.can_retain_sources({*prepared})))return {false,"Texture image is invalid or exceeds the retained source budget"};
  if(source.kind==GraphTextureSourceKind::group) {
    (void)editor_.evaluation.evaluator();
    const auto& proxies=editor_.frame.scene().manipulation_proxies;
    const auto found=std::ranges::find(proxies,source.target,&ManipulationProxy::owner);
    if(found==proxies.end() || found->empty_parent || found->local_bounds.empty())
      return {false,"Group has no evaluated artwork bounds; add artwork and evaluate before assigning."};
    source.bounds=found->local_bounds;
  }
  std::vector<Uuid> made;
  const auto result=change("Set Surface Texture",[&](Document& doc) {
    if(prepared) {
      if(doc.artboards().empty())return missing();
      source.kind=GraphTextureSourceKind::image;
      source.target=texture_image(doc,*prepared,editor_.session_.active_artboard_id);
      if(source.target.empty())return missing();
    }
    const bool image_source=source.kind==GraphTextureSourceKind::image;
    for(const auto& material:materials) {
      const auto* current=doc.surface_materials.graph(material);
      const auto* output=current?shader_surface_output(*current):nullptr;
      if(!output)return ActionResult{false,"Every selected Material needs a Material graph"};
      const auto port=normal?std::size_t{0}:graph_property_port(*output,input);
      if(port>=output->inputs.size() || (!normal && port<graph_native_input_count(*output)))
        return ActionResult{false,"This Surface input takes no texture"};
      auto graph=*current;
      auto* surface=&*std::ranges::find(graph.nodes,PropertyGraphNodeKind::shader_output,&PropertyGraphNode::kind);
      if(source.kind==GraphTextureSourceKind::none) {
        surface->inputs[port].reset();
        if(port<surface->input_outputs.size())surface->input_outputs[port].clear();
        if(!doc.surface_materials.set_graph(material,std::move(graph)))return missing();
        continue;
      }
      const auto* driver=surface_texture_driver(graph,*surface,port);
      const auto wanted=image_source?PropertyGraphNodeKind::shader_image_texture:PropertyGraphNodeKind::shader_canvas_texture;
      Uuid texture;
      if(driver && driver->kind==wanted) {
        texture=driver->id;
      } else {
        // A new texture node left of the Surface Output, read the way the input needs (8.1):
        // Color for Base Color and Emission, Data otherwise; Opacity reads Alpha, other numbers the
        // Color (a Color into a Number input gives its luminance: a grey map's value).
        const auto at=surface->position;
        const auto surface_id=surface->id;
        auto& node=add_shader_node(graph,image_source?"shader_image_texture":"shader_canvas_texture",
                                   Point{at.x-(normal?560:300),at.y+40.0*double(port)});
        texture=node.id;
        if(!color_input)set_choice(node,kShaderInterpretation,"data");
        // The texture's output socket the input reads.
        const std::string socket=input==kShaderOpacity?"alpha":"color";
        Uuid driven=texture;
        std::string driven_socket=socket;
        if(normal) {
          auto& map=add_shader_node(graph,"shader_normal_map",Point{at.x-260,at.y});
          const auto color=graph_property_port(map,"shader.normal_color");
          map.inputs[color]=texture;
          map.input_outputs.resize(map.inputs.size());
          map.input_outputs[color]=socket;
          driven=map.id;
          driven_socket.clear();
        }
        auto& wired=*std::ranges::find(graph.nodes,surface_id,&PropertyGraphNode::id);
        wired.inputs[port]=driven;
        wired.input_outputs.resize(wired.inputs.size());
        wired.input_outputs[port]=driven_socket;
      }
      if(!doc.surface_materials.set_graph(material,std::move(graph)))return missing();
      if(!doc.surface_materials.set_graph_texture_source(material,texture,source))
        return ActionResult{false,"Texture source is missing, unsupported, or would create an artwork dependency cycle; nothing changed."};
      made.push_back(texture);
    }
    return ActionResult{true,{}};
  });
  if(result.ok && created)*created=std::move(made);
  return result;
}
ActionResult MaterialCommands::add_image_textures(const Uuid& material,const std::vector<MaterialTextureFile>& files,
    Point position,std::vector<Uuid>* created) {
  if(files.empty() || files.size()>64)return {false,"Drop 1 to 64 images"};
  std::vector<ImageIntent> loaded;
  for(const auto& file:files) {
    if(file.existing.empty()==!file.prepared)return {false,"Each texture file is an existing texture image or a prepared file"};
    if(!file.prepared)continue;
    const auto& image=*file.prepared;
    if(!valid_image(image) || !image.original || image.original->bytes.empty() || !material_texture_image_supported(image))
      return {false,"Only PNG and JPEG images can be texture sources"};
    loaded.push_back(image);
  }
  if(!loaded.empty() && !editor_.images.can_retain_sources(loaded))return {false,"The images exceed the retained source budget"};
  std::vector<Uuid> made;
  const auto result=change(files.size()==1?"Add Image Texture":"Add Image Textures",[&](Document& doc) {
    const auto* current=doc.surface_materials.graph(material);
    if(!current || doc.artboards().empty())return missing();
    auto graph=*current;
    std::vector<GraphTextureSource> sources;
    for(std::size_t i=0;i<files.size();++i) {
      const auto id=files[i].existing.empty()?texture_image(doc,*files[i].prepared,editor_.session_.active_artboard_id):
          files[i].existing;
      if(!files[i].existing.empty()) {
        const auto* found=doc.raster.find_image(id);
        if(!found || !found->material_texture)return missing();
      }
      if(id.empty())return missing();
      sources.push_back({GraphTextureSourceKind::image,id,0,{},{}});
      made.push_back(add_shader_node(graph,"shader_image_texture",Point{position.x,position.y+260.0*double(i)}).id);
    }
    if(!doc.surface_materials.set_graph(material,std::move(graph)))return missing();
    for(std::size_t i=0;i<made.size();++i)
      if(!doc.surface_materials.set_graph_texture_source(material,made[i],sources[i]))return missing();
    return ActionResult{true,{}};
  });
  if(result.ok && created)*created=std::move(made);
  return result;
}
ActionResult MaterialCommands::refresh_graph_texture_bounds(const Uuid& material,const Uuid& node) {
  return change("Refresh Texture Bounds",[&](Document& doc) {
    (void)editor_.evaluation.evaluator();
    const auto* graph=doc.surface_materials.graph(material);
    const auto found=graph?std::ranges::find(graph->nodes,node,&PropertyGraphNode::id):std::vector<PropertyGraphNode>::const_iterator{};
    if(!graph || found==graph->nodes.end() || found->texture_source.kind!=GraphTextureSourceKind::group)
      return ActionResult{false,"Refresh Bounds requires a Canvas Texture node reading a Group"};
    auto source=found->texture_source;
    const auto& proxies=editor_.frame.scene().manipulation_proxies;
    const auto proxy=std::ranges::find(proxies,source.target,&ManipulationProxy::owner);
    if(!doc.find_group(source.target) || proxy==proxies.end() || proxy->empty_parent || proxy->local_bounds.empty())
      return ActionResult{false,"Group is missing or empty; restore its artwork before refreshing bounds"};
    source.bounds=proxy->local_bounds;
    if(!doc.surface_materials.set_graph_texture_source(material,node,source))return missing();
    return ActionResult{true,{}};
  });
}
ActionResult MaterialCommands::calculate_texture_frames(const Uuid& material,const std::vector<Uuid>& nodes) {
  if(nodes.empty() || nodes.size()>512)return {false,"Choose Image Texture nodes"};
  // The folder is read before the edit; the edit only stores the numbers.
  const auto* current=editor_.session_.document.surface_materials.graph(material);
  if(!current)return missing();
  std::vector<std::pair<Uuid,std::pair<std::int64_t,std::int64_t>>> ranges;
  for(const auto& id:nodes) {
    const auto* node=graph_node(*current,id);
    if(!node || node->kind!=PropertyGraphNodeKind::shader_image_texture || node->texture_source.kind!=GraphTextureSourceKind::image)
      return {false,"Calculate needs Image Texture nodes that read an image file"};
    const auto* image=editor_.session_.document.raster.find_image(node->texture_source.target);
    if(!image || image->locator.empty())return {false,"The texture's image file is missing; relink it first"};
    const auto range=texture_sequence_range(reference_file_path(image->locator));
    if(!range)return {false,"The texture's file name has no frame number, or its folder cannot be read: "+image->locator};
    ranges.emplace_back(id,*range);
  }
  return change("Calculate Texture Frames",[&](Document& doc) {
    const auto* graph=doc.surface_materials.graph(material);
    if(!graph)return missing();
    auto edited=*graph;
    for(const auto& [id,range]:ranges) {
      const auto found=std::ranges::find(edited.nodes,id,&PropertyGraphNode::id);
      if(found==edited.nodes.end() || !set_graph_shader_value(*found,kShaderFrameStart,range.first) ||
         !set_graph_shader_value(*found,kShaderFrameEnd,range.second))
        return ActionResult{false,"A frame number is outside 0 to 999999999"};
    }
    if(!doc.surface_materials.set_graph(material,std::move(edited)))return missing();
    return ActionResult{true,{}};
  });
}
ActionResult MaterialCommands::reload_graph_textures(const Uuid& material,const std::vector<Uuid>& nodes,
    const TexturePreparer& prepare) {
  if(nodes.empty() || nodes.size()>512 || !prepare)return {false,"Choose Image Texture nodes"};
  const auto& document=editor_.session_.document;
  const auto* graph=document.surface_materials.graph(material);
  if(!graph)return missing();
  std::vector<ImageIntent> changed;
  std::vector<Uuid> seen;
  for(const auto& id:nodes) {
    const auto* node=graph_node(*graph,id);
    const auto* image=node && node->kind==PropertyGraphNodeKind::shader_image_texture &&
        node->texture_source.kind==GraphTextureSourceKind::image ? document.raster.find_image(node->texture_source.target) : nullptr;
    if(!image || image->locator.empty())return {false,"Reload needs Image Texture nodes that read an image file"};
    if(std::ranges::find(seen,image->id)!=seen.end())continue;
    seen.push_back(image->id);
    forget_texture_sequence(reference_file_path(image->locator));
    ImageIntent prepared;
    try {
      prepared=prepare(image->locator,image->embedded);
    } catch(const std::exception& error) {
      return {false,"Cannot read "+image->locator+": "+error.what()};
    }
    if(prepared.digest==image->digest)continue;
    auto reloaded=*image;
    reloaded.original=prepared.original;
    reloaded.digest=prepared.digest;
    reloaded.width=prepared.width;
    reloaded.height=prepared.height;
    changed.push_back(std::move(reloaded));
  }
  // Unchanged files: only the cached frames were dropped.
  if(changed.empty())return {true,{}};
  return editor_.images.replace_images(std::move(changed),"Reload Texture");
}
ActionResult MaterialCommands::create(std::string name,Uuid* created) {
  Uuid id;
  const auto result=change("New Material",[&](Document& doc) {
    SurfaceMaterial value;value.name=std::move(name);
    value.graph=new_material_graph();
    id=doc.surface_materials.create(std::move(value));return id.empty()?missing():ActionResult{true,{}};
  });
  if(result.ok){select(id);if(created)*created=id;}return result;
}
ActionResult MaterialCommands::duplicate(const Uuid& source,Uuid* created) {
  Uuid id;
  const auto result=change("Duplicate Material",[&](Document& doc) {
    id=doc.surface_materials.duplicate(source);return id.empty()?missing():ActionResult{true,{}};
  });
  if(result.ok){select(id);if(created)*created=id;}return result;
}
ActionResult MaterialCommands::rename(const Uuid& id,std::string name) {
  return change("Rename Material",[&](Document& doc){return doc.surface_materials.rename(id,std::move(name))?ActionResult{true,{}}:missing();});
}
ActionResult MaterialCommands::erase(const std::vector<Uuid>& ids) {
  return change("Delete Materials",[&](Document& doc) {
    for(const auto& id:ids) {
      for(const auto& tag:doc.surface_materials.all().tags)if(tag.material==id && !editable(doc,tag.owner))return missing();
      if(!doc.surface_materials.erase(id))return missing();
    }
    return ActionResult{true,{}};
  });
}
ActionResult MaterialCommands::delete_unused() {
  std::vector<Uuid> ids;
  const auto& family=editor_.session_.document.surface_materials;
  // Disabled/occluded assignments remain uses: deleting unused must preserve authored links.
  for(const auto& item:family.all().items)
    if(std::ranges::none_of(family.all().tags,[&](const auto& tag){return tag.material==item.id;}))ids.push_back(item.id);
  return erase(ids);
}
ActionResult MaterialCommands::reset_imported(const std::vector<Uuid>& ids) {
  return change("Reset Materials to Imported",[&](Document& doc) {
    for(const auto& id:ids)if(!doc.surface_materials.reset_imported(id))return missing();
    return ActionResult{true,{}}; // The graph is rebuilt from the file; keys on its old nodes go.
  });
}
ActionResult MaterialCommands::assign(const std::vector<Uuid>& owners,const Uuid& material,std::optional<SurfaceSlot> slot,Uuid* created) {
  Uuid id;
  const auto result=change("Assign Material Tag",[&](Document& doc) {
    if(owners.empty())return missing();
    const auto linked=document_material(doc,material);
    if(!material.empty() && linked.empty())return missing();
    for(const auto& owner:owners) {
      if(!editable(doc,owner))return missing();
      SurfaceMaterialTag tag;tag.owner=owner;tag.material=linked;tag.slot=slot;
      id=doc.surface_materials.assign(std::move(tag));if(id.empty())return missing();
    }
    return ActionResult{true,{}};
  });
  if(result.ok && created)*created=id;
  return result;
}
ActionResult MaterialCommands::relink(const std::vector<Uuid>& tags,const Uuid& material) {
  return change("Relink Material Tags",[&](Document& doc) {
    if(tags.empty())return missing();
    const auto linked=document_material(doc,material);
    if(!material.empty() && linked.empty())return missing();
    for(const auto& id:tags) {
      const auto* tag=doc.surface_materials.find_tag(id);
      if(!tag || !editable(doc,tag->owner) || !doc.surface_materials.edit_tag(id,linked,tag->slot))return missing();
    }
    return ActionResult{true,{}};
  });
}
ActionResult MaterialCommands::set_surface(const std::vector<Uuid>& tags,std::optional<SurfaceSlot> slot) {
  return change("Set Material Surface",[&](Document& doc) {
    if(tags.empty())return missing();
    for(const auto& id:tags) {
      const auto* tag=doc.surface_materials.find_tag(id);
      if(!tag || !editable(doc,tag->owner) || !doc.surface_materials.edit_tag(id,tag->material,slot))return missing();
    }
    return ActionResult{true,{}};
  });
}
ActionResult MaterialCommands::make_unique(const Uuid& tag_id,Uuid* created) {
  Uuid id;
  const auto result=change("Make Material Unique",[&](Document& doc) {
    const auto* tag=doc.surface_materials.find_tag(tag_id);
    if(!tag || !editable(doc,tag->owner))return missing();
    const auto value=*tag;
    id=doc.surface_materials.duplicate(value.material);
    if(id.empty() || !doc.surface_materials.edit_tag(tag_id,id,value.slot))return missing();
    return ActionResult{true,{}};
  });
  if(result.ok){select(id);if(created)*created=id;}return result;
}
ActionResult MaterialCommands::restore_imported(const Uuid& reference) {
  return change("Restore Imported Assignments",[&](Document& doc) {
    const auto* image=doc.raster.find_image(reference);
    if(!image || !image->gltf_source || !editable(doc,reference))return missing();
    std::vector<Uuid> proxies(image->gltf_source->nodes.size());
    for(const auto& group:doc.groups())if(group.gltf_proxy && group.gltf_proxy->reference==reference) {
      const auto& p=*group.gltf_proxy;
      if(!editable(doc,group.id) || p.revision!=image->digest || p.node>=proxies.size())return missing();
      proxies[p.node]=group.id;
    }
    for(std::size_t i=0;i<proxies.size();++i)if(image->gltf_source->nodes[i].mesh && proxies[i].empty())return missing();
    doc.surface_materials.import_assignments(reference,proxies,true);return ActionResult{true,{}};
  });
}
ActionResult MaterialCommands::select_users(const std::vector<Uuid>& ids) {
  std::vector<Uuid> users;
  for(const auto& id:ids) {
    if(!editor_.session_.document.surface_materials.find(id))return missing();
    for(const auto& owner:editor_.session_.document.surface_materials.users(id))
      if(std::ranges::find(users,owner)==users.end())users.push_back(owner);
  }
  return editor_.session.set_selection(users,users.empty()?std::optional<Uuid>{}:users.front());
}
}
