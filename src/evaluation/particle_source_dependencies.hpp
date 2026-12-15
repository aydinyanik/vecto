#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/modifier_input.hpp"
#include "vecto/core/graph_particles.hpp"
#include "vecto/core/node_graph_fields.hpp"
#include "vecto/core/node_graph_groups.hpp"
#include "vecto/core/particle_references.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/physics_force.hpp"
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core::particle_cache_detail {
inline bool particle_appearance_parameter(std::string_view field) {
  return field=="particles.opacity"||field=="particles.orientation"||field=="prototype.color"||
      field=="prototype.use_color"||field=="appearance.scale"||field=="appearance.opacity"||field=="appearance.rotation";
}
inline bool particle_live_input(const PropertyGraphNode& node,std::size_t port,bool birth_appearance) {
  return graph_is_particle(node.kind)&&port<node.input_properties.size()&&
      particle_appearance_parameter(node.input_properties[port])&&
      !(birth_appearance&&node.kind==PropertyGraphNodeKind::particle_prototypes);
}
inline bool particle_live_property(std::string_view property) {
  if(const auto component=parse_color_component_property(property))property=component->color_property;
  return property=="particle.opacity"||property=="particle.color"||property=="particle.orientation";
}
inline std::optional<PropertyGraphNodeKind> particle_appearance_property(
    const Document& document,const Uuid& owner,std::string_view property) {
  if(const auto component=parse_color_component_property(property))property=component->color_property;
  if(!property.starts_with(kNodeGraphPrefix))return {};
  for(const auto& graph:graph_scopes(document,owner))if(const auto* source=graph_instance_source(document,graph))
    for(const auto& node:source->nodes)if(const auto* type=graph_particle_type(node.kind))
      for(const auto& field:type->properties)if(particle_appearance_parameter(field.id)&&
          property==graph_parameter_property(graph.id,node.id,field.id))return node.kind;
  return {};
}
inline bool live_property(const Document& document,const Uuid& owner,std::string_view property) {
  if(const auto* particle=document.find_generate_modifier(owner);particle&&particle->kind==GenerateModifierKind::particle_system&&
      !particle->field_assignments.empty())return false; // A mapped color can drive next-tick size.
  // Color-valued graph defaults and Field remaps may drive numeric motion.
  if(const auto component=parse_color_component_property(property))property=component->color_property;
  if(property.starts_with(kNodeGraphPrefix))return particle_appearance_property(document,owner,property).has_value();
  if(field_layer_for_property(document,owner,property))return false;
  if(animatable_property_type(document,owner,property)==AnimationValueType::color)return true;
  return particle_live_property(property)||
      property==kEffectorOpacity||property==kEffectorHue||property==kEffectorSaturation||
      property==kEffectorLightness||property=="effector.color"||property==kNodeOpacity||property=="cloner.opacity"||
      (property.starts_with("appearance.entry.")&&property.ends_with(".compositing.opacity"));
}

inline std::vector<FieldAssignment> motion_fields(const Document& document,const Uuid& owner,
    const std::vector<FieldAssignment>& fields) {
  std::set<std::string> targets;
  for(const auto& field:fields)for(const auto& target:field.target_properties)
    if(!live_property(document,owner,target))targets.insert(target);
  // The wildcard includes motion even when its current amplitude is zero.
  std::set<std::string> kept;
  for(const auto& target:targets)for(const auto& field:field_layers_for_target(fields,target))kept.insert(field.id.text());
  auto result=fields;
  std::erase_if(result,[&](const auto& field){return !kept.contains(field.id.text());});
  for(auto& field:result)std::erase_if(field.target_properties,[&](const auto& target){return live_property(document,owner,target);});
  return result;
}

// A source closure, rather than an artboard closure: ancestors supply coordinate
// systems, descendants supply captured geometry, and paint is retained only when
// something reads it as data (for example Halftone or a scalar Sampler Effector).
struct Dependencies final {
  struct NodeUse final {
    bool parameters{};
    std::set<std::size_t> inputs,defaults;
    std::set<std::string> sockets;
    friend bool operator==(const NodeUse&,const NodeUse&)=default;
  };
  struct GraphUse final {
    bool enabled{};
    std::map<std::string,NodeUse> nodes;
    std::set<std::string> inputs,outputs;
    friend bool operator==(const GraphUse&,const GraphUse&)=default;
  };
  using GraphKey=std::pair<std::string,std::string>;
  // artwork follows a captured prototype branch; surface retains only local
  // paint (fallback owner / ancestors), without repainting emitter/force inputs.
  enum : unsigned { spatial=1, branch=2, paint=4, artwork=8, surface=16 };
  const Document& document;
  Uuid system;
  std::stop_token stop;
  bool birth_appearance{};
  std::map<std::string,unsigned> objects;
  std::map<std::string,std::vector<NodeGraphTag>> graphs;
  std::set<std::string> groups,styles,paint_styles;
  std::map<GraphKey,GraphUse> graph_uses;
  std::vector<Uuid> pending;

  unsigned usage(const Uuid& id) const {
    const auto found=objects.find(id.text());return found==objects.end()?0:found->second;
  }
  bool painted(const Uuid& id) const {return (usage(id)&(paint|artwork|surface))||paint_styles.contains(id.text());}
  bool live_particle(const Uuid& id) const {
    if(const auto* particle=document.find_generate_modifier(id);particle&&!particle->field_assignments.empty())return false;
    return birth_appearance&&id==system&&!(usage(id)&paint);
  }
  bool render_only(const Uuid& id,std::string_view property) const {
    if (const auto* particle=document.find_generate_modifier(id);particle && particle->kind==GenerateModifierKind::particle_system && !particle->field_assignments.empty()) return false;
    if(const auto* camera=document.find_group(id);camera&&camera->camera&&!(usage(id)&branch)&&property.starts_with("camera."))return true;
    if(birth_appearance)if(const auto kind=particle_appearance_property(document,id,property))
      return *kind!=PropertyGraphNodeKind::particle_prototypes;
    if(live_particle(id)&&particle_live_property(property))return true;
    return !painted(id)&&live_property(document,id,property);
  }
  void add(const Uuid& id,unsigned flags=branch) {
    if(id.empty())return;
    auto& old=objects[id.text()];flags|=spatial;
    if((old|flags)==old)return;
    old|=flags;pending.push_back(id);
    // Artboards own roots but are deliberately not returned by parent_of().
    if(const auto* board=document.owning_artboard(id))add(board->id,spatial);
    for(auto parent=document.parent_of(id);parent;parent=document.parent_of(*parent)) {
      auto& parent_flags=objects[parent->text()];
      const unsigned required=spatial|(flags&paint)|((flags&(artwork|surface))?surface:0u);
      if((parent_flags|required)!=parent_flags){parent_flags|=required;pending.push_back(*parent);}
    }
  }
  void ref(const std::optional<Uuid>& id,unsigned flags=branch){if(id)add(*id,flags);}
  void fields(const std::vector<FieldAssignment>& values) {
    for(const auto& field:values)if(field.kind==FieldLayerKind::source)add(field.field_id);
  }
  void effectors(const std::vector<EffectorAssignment>& values,unsigned flags) {
    for(const auto& value:values)add(value.effector_id,flags);
  }
  void points(const PointGenerationIntent& value,unsigned flags) {
    ref(value.cloner_area_reference,flags);ref(value.cloner_path_reference,flags);
    ref(value.cloner_point_cloud_reference,flags);effectors(value.cloner_effectors,flags);
  }
  void entries(const std::vector<AppearanceEntry>& values,unsigned flags) {
    for(const auto& entry:values){ref(entry.material.sdf_source,flags);ref(entry.material.curvature_source,flags);ref(entry.material.thickness_source,flags);for(const auto& occluder:entry.material.curvature_occluders)ref(std::optional<Uuid>{occluder},flags);}
  }
  void sampled_paint(const Uuid& id) {
    if(const auto* board=document.owning_artboard(id))for(const auto& child:board->children)add(child,branch|paint);
  }
  GraphUse& use_graph(const NodeGraphRef& ref) {
    const auto authored=graph_authored_ref(document,ref);
    auto& use=graph_uses[{authored.owner.text(),authored.tag.text()}];
    add(authored.owner,spatial);
    if(const auto* definition=document.find_node_group(authored.owner);definition&&groups.insert(definition->id.text()).second)
      for(const auto& node:definition->nodes)
        if(node.kind==PropertyGraphNodeKind::group_input||node.kind==PropertyGraphNodeKind::group_output)
          use.nodes.try_emplace(node.id.text());
    return use;
  }
  NodeUse& use_node(const NodeGraphRef& ref,const Uuid& id) {
    auto& use=use_graph(ref);
    const auto* scope=node_graph(document,ref);
    const auto* node=scope?graph_node(*scope,id):nullptr;
    auto* settings=&use.nodes[id.text()];
    std::size_t depth{};
    while(node) {
      settings=&use.nodes[node->id.text()];
      if(!node->group_definition.empty())(void)use_graph({node->group_definition,node->group_definition,{}});
      if(node->settings_source.empty())break;
      if(++depth>scope->nodes.size())throw std::runtime_error("Particle graph settings dependency is cyclic");
      node=graph_node(*scope,node->settings_source);
    }
    return *settings;
  }
  // Expansion explicitly identifies each input/output proxy's authored scope
  // and socket. Whether a default is read follows its wire, never its value or
  // equality with an interface default. Uses are unioned across placements.
  void use_expanded(const ExpandedNodeGraph& expanded,const PropertyGraphNode& flat,
      const std::set<std::size_t>& ports) {
    const auto found=expanded.origins.find(flat.id.text());
    if(found==expanded.origins.end())throw std::runtime_error("Particle graph input has no authored origin");
    const auto& origin=found->second;
    const auto* scope=node_graph(document,origin.graph);
    const auto* raw=scope?graph_node(*scope,origin.node):nullptr;
    if(!scope)throw std::runtime_error("Particle graph input scope is unavailable");
    if(origin.socket.empty()) {
      if(!raw)throw std::runtime_error("Particle graph node is unavailable");
      auto& settings=use_node(origin.graph,raw->id);settings.parameters=true;
      auto& wiring=use_graph(origin.graph).nodes[raw->id.text()];
      for(const auto port:ports) {
        wiring.inputs.insert(port);
        if(!graph_input(flat,port))settings.defaults.insert(port);
      }
      if(flat.kind==PropertyGraphNodeKind::group_value&&!graph_input(flat,0))
        for(const auto& value:flat.group_values)settings.sockets.insert(value.socket.text());
      return;
    }
    if(!raw||raw->kind==PropertyGraphNodeKind::group_input) {
      auto& child=use_graph(origin.graph);child.inputs.insert(origin.socket);
      if(origin.graph.path.empty())throw std::runtime_error("Particle graph input has no group placement");
      auto parent=origin.graph;const auto placement=parent.path.back();parent.path.pop_back();
      auto& settings=use_node(parent,placement);
      const auto socket=std::ranges::find(scope->group_inputs,Uuid{origin.socket},&GraphSocketDefinition::id);
      if(socket==scope->group_inputs.end())throw std::runtime_error("Particle graph input socket is unavailable");
      use_graph(parent).nodes[placement.text()].inputs.insert(static_cast<std::size_t>(socket-scope->group_inputs.begin()));
      if(!graph_input(flat,0))settings.sockets.insert(origin.socket);
    } else {
      const auto* placement=graph_node_settings(*scope,raw->id);
      const auto* definition=placement?document.find_node_group(placement->group_definition):nullptr;
      if(!definition)throw std::runtime_error("Particle graph output definition is unavailable");
      (void)use_node(origin.graph,raw->id);
      const NodeGraphRef child{definition->id,definition->id,{}};
      use_graph(child).outputs.insert(origin.socket);
      const auto socket=std::ranges::find(definition->group_outputs,Uuid{origin.socket},&GraphSocketDefinition::id);
      const auto output=std::ranges::find(definition->nodes,PropertyGraphNodeKind::group_output,&PropertyGraphNode::kind);
      if(socket==definition->group_outputs.end()||output==definition->nodes.end())
        throw std::runtime_error("Particle graph output socket is unavailable");
      auto& settings=use_node(child,output->id);
      use_graph(child).nodes[output->id.text()].inputs.insert(static_cast<std::size_t>(socket-definition->group_outputs.begin()));
      if(!graph_input(flat,0))settings.sockets.insert(origin.socket);
    }
  }
  static GraphSocketDefinition key_socket(GraphSocketDefinition socket,bool used) {
    socket.name="Socket";socket.description.clear();socket.unit.clear();
    socket.minimum=-std::numeric_limits<double>::max();socket.maximum=std::numeric_limits<double>::max();
    socket.initial_y=socket.initial_z=0;
    if(socket.type==GraphSocketType::integer)socket.initial=std::int64_t{};
    else if(socket.type==GraphSocketType::boolean)socket.initial=false;
    else if(socket.type==GraphSocketType::color)socket.initial=Color{255,255,255,255};
    else if(socket.type==GraphSocketType::enumeration) {
      if(!used)socket.choices="unused";
      socket.initial=socket.choices.substr(0,socket.choices.find('|'));
    } else if(socket.type==GraphSocketType::string)socket.initial=std::string{};
    else socket.initial=0.;
    return socket;
  }
  NodeGraphTag project_graph(const Uuid& owner,const NodeGraphTag& source) const {
    const auto at=graph_uses.find({owner.text(),source.id.text()});
    if(at==graph_uses.end())throw std::runtime_error("Particle graph key has no dependency mask");
    const auto& use=at->second;
    auto graph=resolved_graph_settings(source);graph.name="Node Graph";graph.preset.clear();
    if(!use.enabled)graph.enabled=true;
    for(auto& socket:graph.group_inputs)socket=key_socket(socket,use.inputs.contains(socket.id.text()));
    for(auto& socket:graph.group_outputs)socket=key_socket(socket,use.outputs.contains(socket.id.text()));
    std::erase_if(graph.nodes,[&](const auto& node){return !use.nodes.contains(node.id.text());});
    for(auto& node:graph.nodes) {
      const auto& used=use.nodes.at(node.id.text());
      node.position={};node.name.clear();
      for(std::size_t port=0;port<node.inputs.size();++port)if(!used.inputs.contains(port)) {
        node.inputs[port].reset();if(port<node.input_outputs.size())node.input_outputs[port].clear();
      }
      if(const auto type=graph_native_type(node))for(std::size_t i=0;i<node.native_values.size()&&i<type->properties.size();++i)
        if(!used.defaults.contains(graph_native_input_count(node)+i))node.native_values[i]=type->properties[i].initial;
      const auto initial=graph_input_defaults(node.kind);
      for(std::size_t port=0;port<node.input_values.size();++port)if(!used.defaults.contains(port))node.input_values[port]=initial[port];
      if(!used.parameters) {
        node.number=0;
        // group_value stores its socket type here, including linked placements.
        if(node.kind!=PropertyGraphNodeKind::group_value)node.integer=0;
        node.boolean_values={};node.string_values={};node.vector_values={};
      }
      const auto specs=graph_group_sockets(document,node,node.kind==PropertyGraphNodeKind::group_input);
      for(auto& value:node.group_values)if(!used.sockets.contains(value.socket.text()))
        if(const auto spec=std::ranges::find(specs,value.socket,&GraphSocketDefinition::id);spec!=specs.end()) {
          const auto definition=graph_uses.find({node.group_definition.text(),node.group_definition.text()});
          const bool socket_used=definition!=graph_uses.end()&&
              (node.kind==PropertyGraphNodeKind::group_output?definition->second.outputs:definition->second.inputs).contains(value.socket.text());
          const auto canonical=key_socket(*spec,node.kind==PropertyGraphNodeKind::group_value?!used.sockets.empty():socket_used);
          value.value=canonical.initial;value.y=canonical.initial_y;value.z=canonical.initial_z;
        }
      if(node.value_socket)node.value_socket=key_socket(*node.value_socket,!used.sockets.empty());
    }
    return graph;
  }
  bool graph_track_used(const Uuid& owner,std::string_view property) const {
    if(const auto component=parse_color_component_property(property))property=component->color_property;
    for(const auto& graph:graph_scopes(document,owner)) {
      const auto at=graph_uses.find({owner.text(),graph.id.text()});if(at==graph_uses.end())continue;
      if(property==graph_enabled_property(graph.id))return at->second.enabled;
      for(const auto& node:graph.nodes) {
        const auto found=at->second.nodes.find(node.id.text());
        const auto prefix=graph_parameter_property(graph.id,node.id,"");
        if(found==at->second.nodes.end()||!property.starts_with(prefix)||!node.settings_source.empty())continue;
        const auto& use=found->second;const auto field=property.substr(prefix.size());
        if(graph_is_group(node.kind)||node.kind==PropertyGraphNodeKind::group_value) {
          for(const auto& socket:use.sockets) {
            const auto key="socket."+socket;
            if(field==key||field==key+".x"||field==key+".y"||field==key+".z")return true;
          }
          return false;
        }
        if(!use.parameters)return false;
        if(const auto type=graph_native_type(node))
          for(std::size_t i=0;i<type->properties.size();++i)if(field==type->properties[i].id)
            return use.defaults.contains(graph_native_input_count(node)+i);
        for(std::size_t port=0;port<node.inputs.size();++port)
          if(property==graph_input_property(graph.id,node.id,port)||property==graph_boolean_property(graph.id,node.id,port)||
             field=="string."+std::to_string(port)||field=="vector."+std::to_string(port)+".x"||field=="vector."+std::to_string(port)+".y")
            return use.defaults.contains(port);
        return true; // Modes, literal values and implicit native profiles.
      }
    }
    return false;
  }
  bool paint_property_used(const AnimationPropertyAddress& address) const {
    if(address.property.starts_with(kNodeGraphPrefix))return graph_track_used(address.owner,address.property);
    return painted(address.owner)&&!render_only(address.owner,address.property);
  }
  void visit(const Uuid& id) {
    const auto flags=usage(id)&~surface;
    if(const auto* object=document.object_of(id)) {
      if((flags&branch)&&id!=system)
        for(const auto& child:object->children)add(child,branch|(flags&(paint|artwork)));
      if(const auto* layout=document.find_group(id);layout&&layout->layout)
        for(const auto& child:object->children)add(child,branch|(flags&(paint|artwork)));
    }
    // Reference-valued tracks include disabled and future keys. Enabling a track
    // or visiting a later tick must not reveal a dependency absent from the key.
    for(const auto& track:document.composed_read_animation_tracks())if(track.owner==id&&!track.property.starts_with(kNodeGraphPrefix)&&
        (track.value_type==AnimationValueType::reference||track.value_type==AnimationValueType::optional_reference||
         graph_field_reference_parameter(document,id,track.property)))
      for(const auto& key:track.keys)if(const auto* target=std::get_if<std::string>(&key.value);target&&!target->empty())
        add(Uuid{*target},branch|(flags&(paint|artwork))|
            (birth_appearance&&id==system&&track.property=="particle.prototypes"?artwork:0u));
    if(const auto* body=document.physics.rigid_body(id))ref(body->settings_link);
    if(const auto* path=document.find_path(id))for(const auto& contour:path->contours)
      for(const auto& anchor:contour.anchors)if(anchor.binding)add(anchor.binding->controller,spatial);
    if(const auto* value=document.find_instance(id))add(value->source,flags);
    if(const auto* value=document.find_group(id)) {
      fields(value->layout_fields);
      if(value->composition)add(value->composition->source,flags);
      if(value->recording)add(value->recording->video,flags);
    }
    if(const auto* value=document.find_text(id)) {
      if(value->path_binding)add(value->path_binding->path,flags);
      effectors(value->effectors,flags);
      fields(value->field_assignments);
    }
    if(const auto* value=document.find_bend(id)){ref(value->spline,flags);ref(value->rail,flags);fields(value->field_assignments);}
    if(const auto* value=document.find_blend(id)) {
      ref(value->source_a,flags);ref(value->source_b,flags);ref(value->spine,flags);effectors(value->effectors,flags);
    }
    if(const auto* value=document.find_point_cloud(id))effectors(value->effectors,flags);
    if(const auto* value=document.find_point_generator(id)){points(*value,flags);effectors(value->effectors,flags);}
    if(const auto* value=document.find_generate_modifier(id)) {
      if(value->kind!=GenerateModifierKind::particle_system)points(*value,flags);
      fields(value->field_assignments);
      ref(value->halftone.source,branch|paint);ref(value->halftone.custom_shape,flags);
      for(const auto& shape:value->halftone.shapes)add(shape,flags);
      ref(value->circle_packing.target,flags);ref(value->maze.cutters,flags);ref(value->maze.solution_source,flags);
      ref(value->puzzle.outline_shape,flags);ref(value->puzzle.cut_lines,flags);ref(value->puzzle.tab_profile,flags);
      for(const auto& source:value->particles.emitters)add(source,flags);
      ref(value->particles.prototypes,flags);
      if(birth_appearance&&id==system) {
        const auto* collection=value->particles.prototypes?document.find_group(*value->particles.prototypes):nullptr;
        if(collection&&!collection->children.empty())add(collection->id,branch|artwork);
        else add(id,surface);
      }
      for(const auto& binding:value->particles.prototype_bindings)ref(binding.collision_proxy,flags);
      if(id==system&&value->particles.emitters.empty())for(const auto& child:value->children)
        if(child!=value->particles.prototypes&&!document.find_field(child)&&
           !document.physics.find_physics_force(child)&&!document.find_effector(child)&&
           !document.masks.find(child))add(child,flags);
    }
    if(const auto* value=document.find_effector(id)) {
      ref(value->target_node_id,flags);ref(value->spline_path_id,flags);
      fields(painted(id)?value->fields:motion_fields(document,id,value->fields));
      for(const auto& selection:value->text_selections)add(selection.owner,flags);
      bool sampler=value->kind==EffectorKind::sampler,scalar=value->sampler_output==SamplerOutput::scalar;
      for(const auto& track:document.composed_read_animation_tracks())if(track.owner==id)for(const auto& key:track.keys)
        if(const auto* choice=std::get_if<std::string>(&key.value)) {
          sampler|=track.property==kEffectorKind&&*choice=="sampler";
          scalar|=track.property=="effector.sampler.output"&&*choice=="scalar";
        }
      // Scalar Samplers probe composed scene paint, not one explicit branch.
      // Color-output Samplers belong entirely to the live appearance pass.
      if(sampler&&(scalar||painted(id)))sampled_paint(id);
    }
    if(const auto* value=document.find_field(id)) {
      ref(value->path_reference,flags);ref(value->point_reference,flags);ref(value->image_reference,branch|paint);fields(value->fields);
      if(value->kind==FieldKind::selection_set)
        for(const auto& selection:input_matched_sets(document,value->input,document_selection_sets(document)))add(selection.owner,flags);
    }
    if(const auto* value=document.physics.find_physics_force(id))fields(value->fields);
    if(const auto* value=document.physics.fluid(id))ref(value->source,flags);
    if(const auto* appearance=document.appearance.appearance_of(id)) {
      const auto appearance_flags=flags|((usage(id)&surface)?artwork:0u);
      entries(appearance->base_entries,appearance_flags);
      for(const auto& tag_id:appearance->style_tags)if(const auto* tag=document.appearance.find_style_tag(tag_id)) {
        styles.insert(tag->definition.text());if(painted(id))paint_styles.insert(tag->definition.text());
        if(const auto* style=document.appearance.find_style_definition(tag->definition)) {
          entries(style->entries,appearance_flags);
          for(const auto& effect:style->effects) {
            ref(effect.mask_source,appearance_flags);ref(effect.mask_target,appearance_flags);ref(effect.path_blur_source,appearance_flags);
            ref(effect.lens_source,appearance_flags);
            ref(effect.keyer_clean_plate,appearance_flags);ref(effect.keyer_solid_source,appearance_flags);ref(effect.keyer_garbage_source,appearance_flags);
            ref(effect.fx_reference_source,appearance_flags);ref(effect.st_map_source,appearance_flags);ref(effect.texture_source,appearance_flags);ref(effect.focus_blur_source,appearance_flags);ref(effect.surface_source,appearance_flags);ref(effect.surface_reflection_source,appearance_flags);
            ref(effect.light_wrap_source,appearance_flags);ref(effect.light_wrap_point,appearance_flags);
            ref(effect.tone_matte_source,appearance_flags);ref(effect.tone_light_point,appearance_flags);
            ref(effect.refine_matte_keep,appearance_flags);ref(effect.refine_matte_remove,appearance_flags);
            ref(effect.speed_lines_center,appearance_flags);ref(effect.speed_lines_path,appearance_flags);
            ref(effect.lens_flare_light,appearance_flags);ref(effect.lens_flare_dirt_image,appearance_flags);ref(effect.vignette_source,appearance_flags);
            for(const auto& occluder:effect.lens_flare_occluders)ref(occluder.object,appearance_flags);
            for(const auto& shape:effect.halftone_shapes)ref(shape,appearance_flags);
            for(const auto& element:effect.lens_flare.elements)ref(element.image,branch|paint);
            ref(effect.slice_source,appearance_flags);ref(effect.transition_shape_source,appearance_flags);ref(effect.transition_luma_source,branch|paint);
            ref(effect.coordinate_space_source,appearance_flags);
            fields(effect.fields);
          }
          for(const auto& track:document.composed_read_animation_tracks())if(track.owner==style->id&&
              (track.value_type==AnimationValueType::reference||track.value_type==AnimationValueType::optional_reference))
            for(const auto& key:track.keys)if(const auto* target=std::get_if<std::string>(&key.value);target&&!target->empty())
              add(Uuid{*target},appearance_flags);
        }
      }
    }
  }
  bool relevant_write(const Uuid& owner,const PropertyGraphNode& node) const {
    if(node.kind!=PropertyGraphNodeKind::write_property)return false;
    const auto target=resolve_graph_reference(document,owner,node.reference);
    return target&&usage(*target)&&std::ranges::any_of(node.input_properties,[&](const auto& property){
      return !render_only(*target,property);
    });
  }
  void graph_pass() {
    for(const auto& owner:graph_objects(document))for(const auto& source:document.object_of(owner)->node_graphs) {
      if(stop.stop_requested())throw std::runtime_error("Particle definition preparation cancelled");
      const auto* program=graph_instance_source(document,source);
      const NodeGraphRef authored=source.instance_tag.empty()?NodeGraphRef{owner,source.id,{}}:
          NodeGraphRef{source.instance_owner,source.instance_tag,{}};
      const auto expanded=expand_node_graph(document,authored,program?*program:source);
      const auto root=[&](const PropertyGraphNode& node){return relevant_write(owner,node)||
          ((usage(owner)&branch)&&(node.kind==PropertyGraphNodeKind::output_geometry||node.kind==PropertyGraphNodeKind::output_particles));};
      if(std::ranges::none_of(expanded.graph.nodes,root))continue;
      // Graph collections may be empty at another authored frame, or omit an
      // explicit tint; both use the owner's authored appearance at birth.
      if(birth_appearance&&std::ranges::any_of(expanded.graph.nodes,[&](const auto& node){
          return root(node)&&node.kind==PropertyGraphNodeKind::output_particles;}))add(owner,surface);
      use_graph({owner,source.id,{}}).enabled=true;
      std::set<std::string> live;
      std::map<std::string,std::set<std::size_t>> live_ports;
      const auto follow=[&](auto&& self,const Uuid& id)->void {
        if(!live.insert(id.text()).second)return;
        const auto node=std::ranges::find(expanded.graph.nodes,id,&PropertyGraphNode::id);
        if(node==expanded.graph.nodes.end())return;
        const auto target=node->kind==PropertyGraphNodeKind::write_property?
            resolve_graph_reference(document,owner,node->reference):std::nullopt;
        for(std::size_t port=0;port<node->inputs.size();++port) {
          if(particle_live_input(*node,port,birth_appearance))continue;
          if(target&&(port>=node->input_properties.size()||render_only(*target,node->input_properties[port])))continue;
          live_ports[id.text()].insert(port);
          if(const auto& input=node->inputs[port])self(self,*input);
        }
      };
      for(const auto& node:expanded.graph.nodes)if(root(node))follow(follow,node.id);
      for(const auto& node:expanded.graph.nodes)if(live.contains(node.id.text()))use_expanded(expanded,node,live_ports[node.id.text()]);
      for(const auto& node:expanded.graph.nodes)if(live.contains(node.id.text())&&node.kind==PropertyGraphNodeKind::write_property)
        if(const auto target=resolve_graph_reference(document,owner,node.reference);target&&document.find_effector(*target)&&
            std::ranges::any_of(node.input_properties,[](const auto& property){return property==kEffectorKind||property=="effector.sampler.output";}))
          sampled_paint(*target);
      for(const auto& node:expanded.graph.nodes)if(live.contains(node.id.text())&&node.kind==PropertyGraphNodeKind::field)
        for(std::size_t port=1;port<node.input_properties.size();++port) {
          const auto& property=node.input_properties[port];
          if(property!=kFieldPathReference&&property!=kFieldImageReference&&property!=kFieldPointReference)continue;
          const unsigned flags=branch|(property==kFieldImageReference?paint:0u);
          if(port-1<node.native_values.size())if(const auto* target=std::get_if<std::string>(&node.native_values[port-1]);target&&!target->empty())
            add(Uuid{*target},flags);
          // A connected string expression may select any valid reference at a
          // later tick. Keep its typed candidate set, rather than guessing UUIDs
          // from arbitrary string expressions or sampling only the current time.
          if(graph_input(node,port))for(const auto& candidate:graph_objects(document))
            if(valid_graph_field_reference(document,property,AnimationValue{candidate.text()}))add(candidate,flags);
        }
      for(const auto& node:expanded.graph.nodes)if(live.contains(node.id.text())&&graph_has_target(node.kind)&&node.kind!=PropertyGraphNodeKind::write_property)
        if(const auto target=resolve_graph_reference(document,owner,node.reference)) {
          unsigned flags=branch;
          // Named property reads can route paint into numeric geometry/force inputs.
          for(const auto& consumer:expanded.graph.nodes)if(live.contains(consumer.id.text()))
            for(std::size_t i=0;i<consumer.inputs.size();++i)if(live_ports[consumer.id.text()].contains(i)&&consumer.inputs[i]==node.id&&
                live_property(document,*target,graph_input_output(consumer,i)))flags|=paint;
          add(*target,flags);
        }
    }
    for(const auto& track:document.composed_read_animation_tracks())if(track.property.starts_with(kNodeGraphPrefix)&&
        graph_track_used(track.owner,track.property)&&
        (track.value_type==AnimationValueType::optional_reference||graph_field_reference_parameter(document,track.owner,track.property)))
      for(const auto& key:track.keys)if(const auto* target=std::get_if<std::string>(&key.value);target&&!target->empty())
        add(Uuid{*target},branch|(document.raster.find_image(Uuid{*target})?paint:0u));
  }
  Dependencies(const Document& doc,const Uuid& owner,const PhysicsWorldIntent& world,std::stop_token token,
      bool birth=false,bool world_forces=false)
      :document(doc),system(owner),stop(token),birth_appearance(birth) {
    add(world.artboard,spatial);
    add(owner);
    for(const auto& force:doc.physics.physics_forces()) {
      const auto* board=doc.owning_artboard(force.id);if(!board||board->id!=world.artboard)continue;
      const auto* scope=doc.find_raw_only_animation_track(force.id,"physics.force.all_bodies");
      const bool automatic=force.all_bodies||(scope&&scope->enabled&&!scope->keys.empty());
      const bool excluded=std::ranges::find(force.exclusions,owner)!=force.exclusions.end();
      // Collider/collision coupling belongs to the separate world Force epoch.
      if(world_forces||(!excluded&&(automatic||std::ranges::any_of(force.targets,[&](const auto& target){return target.owner==owner;}))))
        add(force.id,spatial);
    }
    do {
      while(!pending.empty()) {
        if(stop.stop_requested())throw std::runtime_error("Particle definition preparation cancelled");
        auto id=std::move(pending.back());pending.pop_back();visit(id);
      }
      graph_pass();
    }while(!pending.empty());
    for(const auto& id:graph_objects(document))for(const auto& graph:document.object_of(id)->node_graphs)
      if(graph_uses.contains({id.text(),graph.id.text()}))graphs[id.text()].push_back(project_graph(id,graph));
  }
};
} // namespace vecto::core::particle_cache_detail

namespace vecto::core {
// Authored Force/Field/graph closure for one world, independent of particle
// membership. The caller owns the immutable snapshot and charges this key's bytes.
[[nodiscard]] std::string physics_graph_force_source_key(
    const Document&,const PhysicsWorldIntent&,std::stop_token = {});
} // namespace vecto::core
