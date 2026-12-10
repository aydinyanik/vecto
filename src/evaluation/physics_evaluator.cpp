#include "vecto/core/physics_evaluation.hpp"
#include "vecto/core/physics_force_animation.hpp"
#include "fluid_physics.hpp"
#include "physics_constraint_motion.hpp"
#include "vecto/geometry/collision_proxy.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/primitive_frame.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <string_view>

namespace vecto::core {
void append_physics_force_graph_input(const Document&,PhysicsDefinition&,std::stop_token);
namespace {
// Fill/stroke appearance, opacity and blending stay on the render path; collision
// regions come from source geometry and transforms only.
bool appearance_only_property(std::string_view property) {
  return property.starts_with("appearance.") || property == kNodeOpacity ||
      property == kNodeBlendMode;
}
bool unsupported_animation(const Document& doc, const Uuid& id, bool rigid) {
  return std::ranges::any_of(doc.raw_only_animation_tracks(), [&](const auto& track) {
    if (track.owner != id || !track.enabled || track.keys.empty()) return false;
    if (appearance_only_property(track.property)) return false;
    if (track.property == "physics.gravity_scale") return false;
    if (doc.physics.rigid_body(id) && fracture_property(track.property)) return false;
    if(doc.physics.rigid_body(id)&&soft_body_number(track.property))return false;
    if(doc.physics.find_physics_constraint(id)&&(track.property.starts_with("physics.motor.")||
        track.property.starts_with("physics.target.")||track.property.starts_with("physics.break.")||track.property.starts_with("physics.constraint.field.")))return false;
    if(doc.physics.find_physics_force(id)&&(track.property.starts_with("physics.force.")||
        track.property.starts_with(kForceNoiseRemapPrefix)))return false;
    return !rigid || (track.property != kTransformPositionX &&
        track.property != kTransformPositionY && track.property != kTransformRotation);
  });
}
std::string source_eligibility(const Document& doc,const Uuid& id,const Uuid& root,std::size_t& count) {
  if(++count>4096) return "Compound exceeds 4096 source objects";
  const auto* object=doc.object_of(id);
  if(!object || !object->enabled) return "Disabled source objects have no collision geometry";
  if(unsupported_animation(doc,id,id==root)) return "Animated collision geometry, scale or compound-child transforms are unsupported";
  if(id!=root) if(const auto* tag=doc.physics.rigid_body(id);tag && tag->enabled)
    return "Compound children cannot have active Rigid Body tags; remove or disable the child tags";
  if(doc.find_group(id)) {
    if(object->children.empty()) return "An empty Null has no collision geometry";
    for(const auto& child:object->children) {
      if(doc.physics.find_physics_force(child)||doc.physics.find_physics_constraint(child)||doc.masks.find(child)||(doc.find_group(child)&&doc.find_group(child)->children.empty()))continue;
      const auto reason=source_eligibility(doc,child,root,count);if(!reason.empty()) return reason;
    }
  } else {
    if(std::ranges::any_of(object->children,[&](const auto& child){return !doc.physics.find_physics_force(child)&&!doc.physics.find_physics_constraint(child)&&!(doc.find_group(child)&&doc.find_group(child)->children.empty());}))
      return "Post-simulation geometry modifiers are unsupported";
    if(const auto* path=doc.find_path(id)) {
      if(path->contours.empty() || std::ranges::any_of(path->contours,[](const auto& c){return !c.closed;}))
        return "Open contours are unsupported; close the source Curve";
    } else if(const auto* primitive=doc.find_primitive(id)) {
      if(primitive->kind==PrimitiveKind::line || primitive->kind==PrimitiveKind::arc ||
         primitive->kind==PrimitiveKind::spiral || primitive->kind==PrimitiveKind::grid)
        return "Open or stroke-only primitives are unsupported collision sources";
    } else return "Collision sources support closed Curves, primitives and ordinary Nulls";
  }
  const auto matrix=doc.world_matrix(id);
  if(!matrix || !inverse(*matrix)) return "Collider or parent transform is singular";
  return {};
}
// `keys`, when given, receives each region's node id (a Breakable leaf key).
void collect_regions(const Document& doc,const Uuid& id,const AffineTransform& board_inverse,
    Point body_origin,std::vector<CanonicalPath>& regions,std::vector<std::string>* keys=nullptr) {
  if(const auto* group=doc.find_group(id)) {
    for(const auto& child:group->children) if(!doc.physics.find_physics_force(child)&&!doc.physics.find_physics_constraint(child))
      collect_regions(doc,child,board_inverse,body_origin,regions,keys);
    return;
  }
  if(keys)keys->push_back(id.text());
  CanonicalPath path;
  if(const auto* primitive=doc.find_primitive(id)) path=make_primitive_path(artboard_sized_primitive(doc,*primitive));
  else if(const auto* curve=doc.find_path(id)) path=evaluate_live_path_corners(*curve);
  auto matrix=compose(board_inverse,*doc.world_matrix(id));matrix.tx-=body_origin.x;matrix.ty-=body_origin.y;
  for(auto& element:path.elements) {
    const int count=element.verb==PathVerb::cubic ? 3 : element.verb==PathVerb::quadratic ? 2 : element.verb==PathVerb::close ? 0 : 1;
    for(int i=0;i<count;++i) element.points[i]=transform_point(matrix,element.points[i]);
  }
  path.bounds={};
  regions.push_back(std::move(path));
}
}
FractureInput fracture_input(const std::vector<CanonicalPath>& regions,const std::vector<std::string>& keys,
    std::array<std::optional<AnimationTrack>,kFracturePropertyCount> tracks) {
  auto source=std::make_shared<FractureSource>();source->tracks=std::move(tracks);
  for(std::size_t i=0;i<regions.size()&&i<keys.size();++i) {
    auto path=regions[i];
    double left=std::numeric_limits<double>::infinity(),top=left,right=-left,bottom=-left;
    for(const auto& element:path.elements)for(int k=0;k<(element.verb==PathVerb::cubic?3:element.verb==PathVerb::quadratic?2:element.verb==PathVerb::close?0:1);++k) {
      const auto p=element.points[k];left=std::min(left,p.x);top=std::min(top,p.y);right=std::max(right,p.x);bottom=std::max(bottom,p.y);
    }
    if(!(left<=right&&top<=bottom))continue;
    path.bounds={left,top,right-left,bottom-top};
    source->retained_bytes+=sizeof(FractureSource::Leaf)+keys[i].capacity()+path.elements.capacity()*sizeof(PathElement);
    source->leaves.push_back({keys[i],std::make_shared<const CanonicalPath>(std::move(path))});
  }
  return {std::move(source)};
}
std::array<std::optional<AnimationTrack>,kFracturePropertyCount> fracture_tracks(const Document& authored,const Uuid& owner) {
  std::array<std::optional<AnimationTrack>,kFracturePropertyCount> tracks;
  for(std::size_t slot=0;slot<kFracturePropertyCount;++slot) {
    const auto* track=authored.find_raw_only_animation_track(owner,slot==kFractureEnabledSlot?kFractureEnabled:
        slot==kFracturePatternSlot?kFracturePattern:kFractureNumbers[slot].id);
    if(track&&track->enabled&&!track->keys.empty())tracks[slot]=*track;
  }
  return tracks;
}
bool operator==(const FractureInput& a,const FractureInput& b) {
  if(a.source==b.source)return true;
  if(!a.source||!b.source||a.source->tracks!=b.source->tracks||a.source->leaves.size()!=b.source->leaves.size())return false;
  for(std::size_t i=0;i<a.source->leaves.size();++i) {
    const auto& x=a.source->leaves[i];const auto& y=b.source->leaves[i];
    if(x.key!=y.key||!x.path!=!y.path||(x.path&&x.path->elements!=y.path->elements)||(x.path&&x.path->fill_rule!=y.path->fill_rule))return false;
  }
  return true;
}
std::string physics_eligibility(const Document& document,const Uuid& owner) {
  if(const auto* generator=document.find_generate_modifier(owner);generator&&generator->kind==GenerateModifierKind::particle_system) {
    if(generator->particles.dimension==ParticleDimension::spatial)return "Box2D supports planar particles only; choose 2D or disable Physics";
    if(const auto* body=document.physics.rigid_body(owner);body&&(body->mode!=RigidBodyMode::dynamic||body->collision_shape==CollisionShapeMode::soft_body))
      return "Particle Physics requires Dynamic Filled Region or Convex Hull bodies";
    return {};
  }
  if(const auto* body=document.physics.rigid_body(owner);body&&body->collision_shape==CollisionShapeMode::soft_body)
    return soft_body_eligibility(document,owner);
  if(const auto* cloner=document.find_generate_modifier(owner);cloner&&cloner->kind==GenerateModifierKind::cloner) {
    // The geometry evaluator owns distribution, references and procedural sources.
    // Physics freezes its evaluated start-frame geometry, not the whole artboard's animation.
    if(!cloner->enabled)return "Disabled Cloners have no collision geometry";
    const auto matrix=document.world_matrix(owner);
    if(!matrix||!inverse(*matrix))return "Collider transform is singular or missing";
    return {};
  }
  if(document.physics.rope(owner))return "Remove Rope before adding Rigid Body";
  if(document.physics.fluid(owner))return "Remove FLIP Fluid before adding Rigid Body";
  std::size_t count{};
  const auto reason=source_eligibility(document,owner,owner,count);if(!reason.empty()) return reason;
  auto current=owner;
  for(;;) {
    const auto parent=document.parent_of(current);
    if(!parent || document.find_artboard(*parent)) break;
    const auto* group=document.object_of(*parent);
    if(!document.find_group(*parent) && !document.physics.find_physics_force(*parent) && !document.physics.find_physics_constraint(*parent))
      return "Physics ancestors must be ordinary Nulls or organizational hinges";
    if(!group->enabled && !document.physics.find_physics_constraint(*parent) && !document.physics.find_physics_force(*parent)) return "Disabled ancestors have no collision geometry";
    if(unsupported_animation(document,*parent,true)) return "Animated collider ancestor scale or geometry is unsupported";
    if(const auto* body=document.physics.rigid_body(*parent);body && body->enabled) return "Nested active rigid bodies are unsupported";
    for(const auto& sibling:group->children)
      if(document.find_bend(sibling)||document.find_generate_modifier(sibling))
        return "Post-simulation geometry modifiers are unsupported";
    current=*parent;
  }
  const auto* board=document.owning_artboard(owner);
  if(!board || !inverse(affine_from(board->transform))) return "Collider artboard transform is singular or missing";
  return {};
}
PhysicsDefinition physics_definition(const Document& authored,const PhysicsWorldIntent& world,
    std::string& warning,CollisionProxyCache* cache,std::stop_token stop,ParticleDefinitionCache* particles) {
  const auto document = sampled_document_at_frame(authored, world.start_frame, 0, {},true);
  PhysicsDefinition definition;definition.world=world;definition.fps=document->timeline(world.artboard).fps;
  auto track_input = [&](const Uuid& owner, std::string_view property) -> std::optional<AnimationTrack> {
    const auto* track = authored.find_raw_only_animation_track(owner, property);
    if (track && track->enabled && !track->keys.empty()) return *track;
    return std::nullopt;
  };
  definition.gravity_x_track = track_input(world.artboard, "physics.world.gravity_x");
  definition.gravity_y_track = track_input(world.artboard, "physics.world.gravity_y");
  for(std::size_t i=0;i<kPhysicsWalls.size();++i)definition.wall_tracks[i]=track_input(world.artboard,kPhysicsWalls[i]);
  const auto* board=document->find_artboard(world.artboard);if(!board) return definition;
  definition.board_width=board->width;definition.board_height=board->height;
  const auto board_inverse=inverse(affine_from(board->transform));
  if(!board_inverse) {warning="Physics artboard transform is singular";return definition;}
  std::size_t proxy_bytes{};
  for(const auto& tag:document->physics.rigid_bodies()) {
    if(const auto* generator=document->find_generate_modifier(tag.owner);generator&&generator->kind==GenerateModifierKind::particle_system)continue;
    if(tag.collision_shape==CollisionShapeMode::soft_body)continue;
    if(const auto* cloner=document->find_generate_modifier(tag.owner);cloner&&cloner->kind==GenerateModifierKind::cloner)continue;
    bool prototype=false;
    for(auto parent=document->parent_of(tag.owner);parent;parent=document->parent_of(*parent))
      if(const auto* g=document->find_generate_modifier(*parent);g&&(g->kind==GenerateModifierKind::cloner||g->kind==GenerateModifierKind::particle_system)){prototype=true;break;}
    if(prototype)continue;
    if(stop.stop_requested()) {warning="Collision construction cancelled";definition.bodies.clear();return definition;}
    const auto* owner_board=document->owning_artboard(tag.owner);
    if(!tag.enabled||!owner_board||owner_board->id!=world.artboard) continue;
    const auto report=[&](const std::string& reason){
      if(!warning.empty()) warning+='\n';
      warning+=std::string(document->name_of(tag.owner))+": "+reason;
    };
    const auto reason=physics_eligibility(document,tag.owner);
    if(!reason.empty()) {report(reason);continue;}
    CollisionBody body;body.intent=tag;body.initial=compose(*board_inverse,*document->world_matrix(tag.owner));
    if(std::hypot(body.initial.tx-world.origin.x,body.initial.ty-world.origin.y)/world.units_per_meter>10000) {
      report("Collider is too far from the simulation origin; adjust physics units");continue;
    }
    auto tracks=fracture_tracks(authored,tag.owner);
    // Breakable bodies keep polygon pieces, which fragments clip at impact time.
    const bool breakable=tag.fracture.enabled||tracks[kFractureEnabledSlot].has_value();
    if(const auto* primitive=document->find_primitive(tag.owner);!breakable && primitive && primitive->kind==PrimitiveKind::circle &&
        tag.collision_shape==CollisionShapeMode::filled_region) {
      const auto& m=body.initial;const double sx=std::hypot(m.a,m.b),sy=std::hypot(m.c,m.d);
      if(std::abs(primitive->width-primitive->height)<1e-8*primitive->width &&
         std::abs(sx-sy)<1e-8*std::max(sx,sy) && std::abs(m.a*m.c+m.b*m.d)<1e-8*sx*sy)
        body.radius=primitive->width*.5*sx;
    }
    if(body.radius>0) {
      if(body.radius/world.units_per_meter<.01||body.radius/world.units_per_meter>1000) {
        report("Circle is outside supported metric extents");continue;
      }
    } else {
      std::vector<CanonicalPath> regions;std::vector<std::string> keys;
      collect_regions(document,tag.owner,*board_inverse,{body.initial.tx,body.initial.ty},regions,breakable?&keys:nullptr);
      if(breakable)body.fracture=fracture_input(regions,keys,std::move(tracks));
      std::string diagnostic;
      if(cache) {if(!cache->build(body,regions,world.units_per_meter,diagnostic,stop)) {report(diagnostic);continue;}}
      else {
        auto proxy=geometry::build_collision_proxy(regions,tag.collision_tolerance,world.units_per_meter,tag.collision_shape,stop);
        if(proxy.cancelled) {definition.bodies.clear();warning="Collision construction cancelled";return definition;}
        if(!proxy.diagnostic.empty()) {report(proxy.diagnostic);continue;}
        body.pieces=std::move(proxy.pieces);
      }
      for(const auto& p:body.pieces) proxy_bytes+=sizeof(p)+p.size()*sizeof(Point);
      if(proxy_bytes>8*1024*1024) {report("World collision proxies exceed 8 MiB");break;}
    }
    body.gravity_track = track_input(tag.owner, "physics.gravity_scale");
    if (tag.mode == RigidBodyMode::kinematic) {
      auto current = std::optional{tag.owner};
      while (current && !authored.find_artboard(*current)) {
        PhysicsTransformInput input{*authored.transform_of(*current), {}};
        for (auto property : {kTransformPositionX, kTransformPositionY, kTransformRotation})
          if (auto track = track_input(*current, property)) input.tracks.push_back(*track);
        body.motion.push_back(std::move(input)); current = authored.parent_of(*current);
      }
      std::ranges::reverse(body.motion);
    }
    definition.bodies.push_back(std::move(body));
  }
  append_cloner_physics(authored,definition,warning,cache,stop);
  append_rope_physics(document,definition,warning,stop);
  append_soft_body_physics(authored,document,definition,warning,stop);
  std::ranges::sort(definition.bodies,{},[](const auto& body){return body.intent.owner.text();});
  append_constraint_motion(authored,*document,definition,warning);
  append_physics_hinges(document,definition,warning);
  for(auto& joint:definition.hinges)if(const auto* source=authored.physics.find_physics_constraint(joint.source.value_or(joint.id))) {
    joint.motor=source->motor;
    for(std::size_t i=0;i<kMotorProperties.size();++i)joint.motor_tracks[i]=track_input(source->id,kMotorProperties[i]);
    joint.target=source->target;joint.breakage=source->breakage;
    for(std::size_t i=0;i<kConstraintNumbers.size();++i)joint.number_tracks[i]=track_input(source->id,kConstraintNumbers[i]);
    for(std::size_t i=0;i<kConstraintFlags.size();++i)joint.flag_tracks[i]=track_input(source->id,kConstraintFlags[i]);
    joint.fields_valid=compile_physics_fields(authored,world.artboard,source->fields,kConstraintDriveField,joint.drive_fields)&&
        compile_physics_fields(authored,world.artboard,source->fields,kConstraintBreakField,joint.break_fields);
    if(!joint.fields_valid) {
      if(!warning.empty())warning+='\n';
      warning+=source->name+": Missing, disabled, cross-artboard, unsupported or simulation-dependent Field; drive and breakage disabled";
    }
    for(auto* fields:{&joint.drive_fields,&joint.break_fields})for(auto& f:*fields) {
      f.strength_track=track_input(source->id,constraint_field_property(f.assignment.field_id));
      f.blend_track=track_input(source->id,constraint_field_property(f.assignment.field_id,true));
    }
  }
  definition.particles=compile_particle_systems(authored,world,warning,stop,particles);
  append_physics_forces(authored,definition,warning);
  append_physics_force_graph_input(authored,definition,stop);
  append_fluid_physics(authored,definition,warning,stop);
  return definition;
}
} // namespace vecto::core
