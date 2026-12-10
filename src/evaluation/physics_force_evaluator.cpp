#include "curve_reference.hpp"
#include "field_reference.hpp"
#include "path_field_spline_3d.hpp"
#include "spatial_field_sampler.hpp"
#include "vecto/core/physics_evaluation.hpp"
#include "vecto/core/physics_force_animation.hpp"
#include "scalar_noise_evaluator.hpp"
#include "field_echo_frame.hpp"
#include "particle_force_sampler.hpp"
#include "particle_source_dependencies.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/graph_field.hpp"
#include "vecto/core/graph_geometry.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "physics_force_memory.hpp"
#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace vecto::core {
namespace {
bool force_motion(const Document& doc,Uuid id,std::vector<PhysicsTransformInput>& result,bool affine_fields=false) {
  while(!doc.find_artboard(id)) {
    const auto* o=doc.object_of(id);if(!o||!o->enabled)return false;
    const auto* generator=doc.find_generate_modifier(id);
    const bool cloner=generator&&(generator->kind==GenerateModifierKind::cloner||generator->kind==GenerateModifierKind::particle_system);
    // Generator placement is independent of simulated occurrence/particle poses.
    if(const auto* body=doc.physics.rigid_body(id);body&&body->enabled&&!cloner)return false;
    if(doc.physics.rope(id)||(generator&&!cloner)||doc.find_bend(id)||doc.find_instance(id))return false;
    PhysicsTransformInput input{o->transform,{}};
    for(const auto& track:doc.raw_only_animation_tracks())if(track.owner==id&&track.enabled&&!track.keys.empty()) {
      if ((doc.physics.find_physics_force(id) || doc.physics.find_physics_constraint(id)) && track.property.starts_with("field.layer.")) continue;
      if(doc.physics.find_physics_force(id)&&(track.property.starts_with("physics.force.")||
          track.property.starts_with(kForceNoiseRemapPrefix)))continue;
     if(doc.find_field(id)&&track.property.starts_with("scalar_noise."))continue;
      if(doc.physics.find_physics_constraint(id)&&(track.property.starts_with("physics.motor.")||track.property.starts_with("physics.target.")||
          track.property.starts_with("physics.break.")||track.property.starts_with("physics.constraint.field.")))continue;
      if(track.property!=kTransformPositionX&&track.property!=kTransformPositionY&&track.property!=kTransformRotation&&
          track.property!=kSpatialEnabled&&!spatial_number(track.property)&&
          !(affine_fields&&(track.property==kTransformScaleX||track.property==kTransformScaleY||
              track.property==kTransformOriginX||track.property==kTransformOriginY))) {
        if(cloner&& !track.property.starts_with("transform."))continue;
        return false;
      }
      input.tracks.push_back(track);
    }
    result.push_back(std::move(input));
    if(!o->parent)break;
    id=*o->parent;
  }
  std::ranges::reverse(result);return true;
}
std::uint32_t stable_key(const Uuid& id) {
  std::uint32_t value=2166136261u;for(unsigned char c:id.text())value=(value^c)*16777619u;return value;
}
bool spatial_field_placement(const PhysicsForceField& field) {
  return std::ranges::any_of(field.motion,[](const auto& input) {
    return input.base.spatial.enabled||std::ranges::any_of(input.tracks,[](const auto& track) {
      return track.property==kSpatialEnabled||spatial_number(track.property);
    });
  });
}
std::size_t force_noise_sample_work(const ScalarNoiseSettings& settings,
    const std::vector<AnimationTrack>& tracks) {
  const auto noise_field=[](std::string_view property) {
    return property.starts_with("scalar_noise.") ? node_noise_animation_field(property)
                                               : force_noise_animation_field(property);
  };
  const auto signal_work = [&](ScalarNoiseSettings noise, std::string_view prefix) {
  std::array<bool,17> families{};families[std::size_t(noise.family)]=true;
  std::array<bool,7> outputs{};outputs[std::size_t(noise.cellular_output)]=true;
  for(const auto& track:tracks) {
    auto field=noise_field(track.property);
    if(!field.starts_with(prefix))continue;
    field.remove_prefix(prefix.size());
    if(field=="use_w")noise.use_w=true;
    if(field=="box_softness")noise.box_softness=1;
    if(field=="gabor_bandwidth") {
      // Continuous interpolation can overshoot its keys; sampled values are
      // clamped to the authored range, whose upper bound is the cost bound.
      noise.gabor_bandwidth=1.;continue;
    }
    if(field!="family"&&field!="cellular_output"&&field!="octaves")continue;
    for(const auto& key:track.keys) {
      auto keyed=noise;
      if(!apply_noise_animation_value(keyed,field,key.value))continue;
      if(field=="family")families[std::size_t(keyed.family)]=true;
      else if(field=="cellular_output")outputs[std::size_t(keyed.cellular_output)]=true;
      else noise.octaves=std::max(noise.octaves,keyed.octaves);
    }
  }
  std::size_t work{};
  // Discrete tracks may change on different ticks. Bound their combinations,
  // not just the authored base or the requested terminal frame.
  for(std::size_t family=0;family<families.size();++family)if(families[family])
    for(std::size_t output=0;output<outputs.size();++output)if(outputs[output]) {
      noise.family=static_cast<ScalarNoiseFamily>(family);
      noise.cellular_output=static_cast<ScalarNoiseCellularOutput>(output);
      work=std::max(work,scalar_noise_sample_work(noise));
    }
  return work;
  };
  return signal_work(settings,"");
}
}
bool compile_physics_fields(const Document& doc,const Uuid& artboard,
    const std::vector<FieldAssignment>& assignments,std::string_view channel,std::vector<PhysicsForceField>& output,bool allow_spatial) {
  const auto* board=doc.find_artboard(artboard);if(!board||!valid_field_layers(assignments))return false;
  if (field_echo_history_frames(assignments, doc.raw_only_animation_tracks()) > kMaxFieldHistoryFrames) return false;
  const auto inv=inverse(affine_from(board->transform));if(!inv)return false;
  for(const auto& a:field_layers_for_target(assignments,channel)) {
    PhysicsForceField item;item.assignment=a;
    const auto prefix="field.layer."+a.id.text()+".";
    for(const auto& track:doc.raw_only_animation_tracks())
      if(track.enabled&&!track.keys.empty()&&track.property.starts_with(prefix))item.layer_tracks.push_back(track);
    if(a.kind!=FieldLayerKind::source) {output.push_back(std::move(item));continue;}
    const auto* field=doc.find_field(a.field_id);
    if(!field||doc.owning_artboard(field->id)!=board||(!allow_spatial&&spatial_inherited(doc,field->id))||
        field->kind==FieldKind::image||field->kind==FieldKind::color_range||field->kind==FieldKind::optical_flow||field->kind==FieldKind::depth_ai||field->kind==FieldKind::object||field->kind==FieldKind::curvature)return false;
    item.intent=*field;
    if(field->kind==FieldKind::path && field->path_reference) {
      const auto world=doc.world_matrix(field->id);
      const auto field_inverse=world?inverse(*world):std::nullopt;
      if(!field_inverse)return false;
      if(const auto path=path_field_curve_reference(EvalContext{},doc,*field->path_reference,*field_inverse)) {
        item.path_reference=std::make_shared<const field_reference::Reference>(
            field_reference::build_reference(*path,{},field->path_closed,field->path_closed));
        item.path_frame=spatial_path_frame(doc,*field->path_reference,*world);
        if(item.path_frame)item.path_spline=PathFieldSpline3D::prepare(doc,*field->path_reference,*item.path_frame);
      }
    }
    if(field->kind==FieldKind::noise) {
      item.noise_base=field->noise;item.noise_fps=board->timeline.fps;
      for(const auto& track:doc.raw_only_animation_tracks())
        if(track.owner==field->id && track.enabled && !track.keys.empty() &&
            !node_noise_animation_field(track.property).empty())item.noise_tracks.push_back(track);
    }
    if(!force_motion(doc,field->id,item.motion,allow_spatial)||!doc.world_matrix(field->id))return false;
    if(!allow_spatial&&spatial_field_placement(item))return false;
    item.transform=compose(*inv,*doc.world_matrix(field->id));if(!inverse(item.transform))return false;
    if(allow_spatial) {item.spatial_transform=spatial_world(doc,field->id);if(!item.spatial_transform)return false;}
    item.canvas_transform=affine_from(board->transform);
    static_cast<VectoObjectIntent&>(item.intent)=VectoObjectIntent{};
    item.intent.enabled=field->enabled;
    output.push_back(std::move(item));
  }
  return true;
}
void sample_physics_field_noise(PhysicsForceField& field,double frame) {
  if(field.intent.kind!=FieldKind::noise)return;
  auto& noise=field.intent.noise;noise=field.noise_base;
  for(const auto& track:field.noise_tracks)if(const auto value=sample_track(track,frame))
    apply_noise_animation_value(noise,node_noise_animation_field(track.property),*value);
  normalize_sampled_noise(noise);
  const double seconds=frame/field.noise_fps;
  noise.w=std::clamp(noise.w+(noise.use_w ? noise.speed*seconds:0.),-1e6,1e6);
}
static void compile_physics_forces(const Document& doc,const PhysicsDefinition& def,std::vector<PhysicsForce>& forces,std::string& warning) {
  const auto* board=doc.find_artboard(def.world.artboard);if(!board)return;
  const auto inv=inverse(affine_from(board->transform));if(!inv)return;
  std::unordered_map<Uuid,std::size_t> bodies;
  for(std::size_t i=0;i<def.bodies.size();++i)bodies.emplace(def.bodies[i].intent.owner,i);
  const auto clone_scope=[&](const Uuid& owner,const CollisionBody& body) {
    for(auto parent=body.cloner;parent;parent=doc.parent_of(*parent))if(*parent==owner)return true;
    return false;
  };
  std::vector<const PhysicsForceIntent*> ordered;
  for(const auto& f:doc.physics.physics_forces())if(f.enabled&&doc.owning_artboard(f.id)==board)ordered.push_back(&f);
  std::ranges::sort(ordered,{},[](auto* f){return f->id.text();});
  std::size_t sample_work{};
  for(const auto* source:ordered) {
    const auto report=[&](std::string reason){if(!warning.empty())warning+='\n';warning+=source->name+": "+reason;};
    if(forces.size()>=kMaxPhysicsForcesPerWorld){report("World exceeds "+std::to_string(kMaxPhysicsForcesPerWorld)+" forces");break;}
    PhysicsForce f;f.intent=*source;f.intent.noise.use_w=true;
    if(!valid_force(*source)||!force_motion(doc,source->id,f.motion)||!doc.world_matrix(source->id)) {
      report("Force placement must be independent of simulation; only rigid placement animation is supported");continue;
    }
    if(source->kind==ForceKind::turbulence&&std::abs(source->noise.speed)>std::min(30.0,def.world.tick_rate/4.0)){report("Noise Speed exceeds one quarter of the physics tick rate");continue;}
    for(std::size_t i=0;i<kForceProperties.size();++i)
      if(const auto* t=doc.find_raw_only_animation_track(source->id,kForceProperties[i]);t&&t->enabled&&!t->keys.empty())f.tracks[i]=*t;
    if(const auto* t=doc.find_raw_only_animation_track(source->id,kForceKind);t&&t->enabled&&!t->keys.empty())f.kind_track=*t;
    for(const auto& track:doc.raw_only_animation_tracks())
      if(track.owner==source->id&&track.enabled&&!track.keys.empty()) {
        if(track.property.starts_with(kForceNoisePrefix))f.noise_tracks.push_back(track);
        else if(track.property.starts_with(kForceNoiseRemapPrefix)) {
          auto& remap=f.remap_tracks.emplace_back(track);
          remap.property="remap."+track.property.substr(kForceNoiseRemapPrefix.size());
        }
        else if(force_setting_base(*source,track.property))f.setting_tracks.push_back(track);
      }
    f.transform=compose(*inv,*doc.world_matrix(source->id));
    f.canvas_transform=affine_from(board->transform);
    if(!inverse(f.transform)){report("Singular force placement");continue;}
    const bool scope_keyed=std::ranges::any_of(f.setting_tracks,[](const auto& t){return t.property==kForceAllBodies;});
    const bool particle_targets=((source->all_bodies||scope_keyed)&&!def.particles.empty())||std::ranges::any_of(source->targets,[&](const auto& target){
      return std::ranges::any_of(def.particles,[&](const auto& system){return system.owner==target.owner;});});
    bool valid=compile_physics_fields(doc,board->id,source->fields,"physics.force.influence",f.fields,particle_targets);
    if(!valid){report("Missing, disabled, cross-artboard, unsupported or simulation-dependent Field; force disabled");continue;}
    struct Target final {ForceTarget value;std::optional<std::size_t> index;bool all{};};
    std::vector<Target> targets;
    if(source->all_bodies||scope_keyed) {
      for(const auto& body:def.bodies)if(!body.rope&&!body.soft_body)targets.push_back({{body.intent.owner},{},true});
      for(const auto& rope:def.ropes)if(std::ranges::none_of(targets,[&](const auto& t){return t.value.owner==rope.owner;}))targets.push_back({{rope.owner},{},true});
      for(const auto& soft:def.soft_bodies)targets.push_back({{soft.owner},{},true});
      for(const auto& system:def.particles)targets.push_back({{system.owner},{},true});
    }
    if(!source->all_bodies||scope_keyed) {
      std::vector<Target> variants;
      for(std::size_t i=0;i<source->targets.size();++i) {
        const auto& target=source->targets[i];
        std::array<bool,3> applications{};applications[std::size_t(target.application)]=true;
        const auto property=force_target_property(target.owner,"application");
        for(const auto& track:f.setting_tracks)if(track.property==property)
          for(const auto& key:track.keys)if(const auto* v=std::get_if<std::int64_t>(&key.value);v&&*v>=0&&*v<3)applications[*v]=true;
        for(std::size_t mode=0;mode<applications.size();++mode)if(applications[mode]) {
          auto copy=target;copy.application=ForceApplication(mode);variants.push_back({copy,i,false});
        }
      }
      for(const auto& variant:variants) {
        const auto& target=variant.value;
        const auto* generator=doc.find_generate_modifier(target.owner);
        if(!generator||generator->kind!=GenerateModifierKind::cloner){targets.push_back(variant);continue;}
        if(std::ranges::find(source->exclusions,target.owner)!=source->exclusions.end())continue;
        bool found{};
        for(const auto& body:def.bodies)if(!body.soft_body&&clone_scope(target.owner,body)) {
          auto copy=variant;copy.value.owner=body.intent.owner;targets.push_back(std::move(copy));found=true;
        }
        for(const auto& soft:def.soft_bodies)if(!soft.bodies.empty()&&clone_scope(target.owner,def.bodies[bodies.at(soft.bodies.front())])) {
          auto copy=variant;copy.value.owner=soft.owner;targets.push_back(std::move(copy));found=true;
        }
        if(!found)report("Target Cloner has no eligible generated bodies: "+target.owner.text());
      }
    }
    std::ranges::stable_sort(targets,{},[](const auto& t){return t.value.owner.text();});
    for(const auto& compiled:targets) {
      auto target=compiled.value;target.multiplier=1; // sampled independently at each tick
      const auto append_site=[&](PhysicsForce::Site site) {
        site.all_bodies=compiled.all;site.target=compiled.index;site.application=target.application;
        if(target.application==ForceApplication::local_point) {
          site.local_frame=def.bodies[site.body].initial;site.local_frame.tx=site.local_frame.ty=0;
        }
        f.sites.push_back(std::move(site));
      };
      if(std::ranges::find(source->exclusions,target.owner)!=source->exclusions.end())continue;
      if(is_particle_3d_target(doc,target.owner))continue; // Consumed by the separate GPU tick runtime.
      if(std::ranges::any_of(def.particles,[&](const auto& system){return system.owner==target.owner;})) {
        if(target.application!=ForceApplication::center||target.tag) {
          report("Particle targets require whole-particle center application, without anchor tags");continue;
        }
        if(std::ranges::any_of(f.fields,[](const auto& field){return field.assignment.kind==FieldLayerKind::source&&
            !particle_force_field_supported(field.intent.kind);})) {
          report("Particle target disabled: its Field requires unsupported clock, membership or painted-source inputs");continue;
        }
        if(std::ranges::none_of(f.particles,[&](const auto& p){return p.owner==target.owner&&p.all_bodies==compiled.all;}))
          f.particles.push_back({target.owner,compiled.index,compiled.all});
        continue;
      }
      if(particle_targets&&std::ranges::any_of(f.fields,spatial_field_placement)) {
        report("Ordinary body target disabled: spatial Field transforms require a spatial particle consumer");continue;
      }
#include "physics_force_rope_sites.inc"
      const auto soft=std::ranges::find(def.soft_bodies,target.owner,&PhysicsDefinition::SoftBody::owner);
      if(soft!=def.soft_bodies.end()) {
        if(soft->cloner&&!soft->bodies.empty()&&std::ranges::any_of(source->exclusions,[&](const auto& id){
          return clone_scope(id,def.bodies[bodies.at(soft->bodies.front())]);
        }))continue;
        if(target.application!=ForceApplication::center||(source->kind==ForceKind::torque&&!f.kind_track)) {
          report("Soft Bodies support whole-mesh force application without rigid torque");continue;
        }
        if(f.sites.size()+soft->bodies.size()>8192){report("Force exceeds 8192 application sites");valid=false;break;}
        double mass{};for(const auto& id:soft->bodies)mass+=def.bodies[bodies.at(id)].particle_mass;
        for(const auto& id:soft->bodies) {
          const auto index=bodies.at(id);
          append_site({index,{},target.multiplier*def.bodies[index].particle_mass/mass,true,stable_key(id),true,target.multiplier});
        }
        continue;
      }
      const auto found=bodies.find(target.owner);
      if(found==bodies.end()){report("Target missing or ineligible: "+target.owner.text());continue;}
      const auto& body=def.bodies[found->second];
      if(body.cloner&&std::ranges::any_of(source->exclusions,[&](const auto& id){return clone_scope(id,body);}))continue;
      if(body.intent.mode!=RigidBodyMode::dynamic)continue;
      std::vector<std::pair<Point,Uuid>> sites;
      if(target.application==ForceApplication::selected_anchors) {
        const auto* path=doc.find_path(target.owner);
        if(!path||!target.tag){report("Selected anchors require a Curve tag");continue;}
        const auto tag=std::ranges::find(path->point_selection_tags,*target.tag,&PointSelectionTag::id);
        if(tag==path->point_selection_tags.end()){report("Missing point selection tag");continue;}
        for(const auto& c:path->contours)for(const auto& a:c.anchors)if(tag->contains(a.id))sites.push_back({a.position,a.id});
        if(sites.empty()||sites.size()!=tag->members.size()){report("Empty or unresolved point selection tag");continue;}
        std::ranges::sort(sites,{},[](const auto& p){return p.second.text();});
      } else sites.push_back({target.point,target.owner});
      if(f.sites.size()+sites.size()>8192){report("Force exceeds 8192 application sites");valid=false;break;}
      for(const auto& [p,id]:sites) {
        const auto q=transform_point(body.initial,p);
        append_site({found->second,{q.x-body.initial.tx,q.y-body.initial.ty},target.multiplier/sites.size(),
          target.application==ForceApplication::center,stable_key(id)});
      }
    }
    if(!valid)continue;
    std::size_t work=1;
    if(source->kind==ForceKind::turbulence||f.kind_track) {
      const bool curl=f.intent.turbulence_mode==TurbulenceMode::curl||
          std::ranges::any_of(f.setting_tracks,[](const auto& track){return track.property==kForceTurbulenceMode;});
      work+=(curl?(f.particles.empty()?4:24):2)*force_noise_sample_work(f.intent.noise,f.noise_tracks);
    }
    std::size_t field_work{};
    for(const auto& field:f.fields)field_work+=field.intent.kind==FieldKind::noise
      ?force_noise_sample_work(field.noise_base,field.noise_tracks):1;
    const auto history = field_echo_history_frames(source->fields, doc.raw_only_animation_tracks());
    work += (history + 1) * field_work;
    f.sample_work=work;
    if(sample_work+work*f.sites.size()>1'000'000){report("Force sample budget exceeded");continue;}
    sample_work+=work*f.sites.size();
    // Only consumed behavior participates in trajectory equality. Renames,
    // navigation, unused tags and unrelated Fields leave the world cache intact.
    static_cast<VectoObjectIntent&>(f.intent)=VectoObjectIntent{};
    f.intent.id=source->id;
    for(auto& target:f.intent.targets)target.tag.reset();
    f.intent.exclusions.clear();f.intent.fields.clear();
    f.intent.noise.use_w=true;
    if(!f.sites.empty()||!f.particles.empty())forces.push_back(std::move(f));
  }
}
void append_physics_forces(const Document& doc,PhysicsDefinition& def,std::string& warning) {
  compile_physics_forces(doc,def,def.forces,warning);
}
#include "physics_force_graph_input.inc"
} // namespace vecto::core
