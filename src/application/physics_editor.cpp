#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/physics_evaluation.hpp"
#include "vecto/core/particle_physics.hpp"
#include "vecto/core/rope.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/fluid_intent.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
#include "owner_tag_editor.inc"
ActionResult PhysicsCommands::add_soft_bodies() {
  Document candidate=editor_.session_.document;std::size_t count{};std::string reason;
  std::vector<std::string_view> unavailable_kinds;
  for(const auto& owner:editor_.session_.selection.ordered) {
    if(editor_.session_.document.effective_lock(owner,LockScope::full_branch)||editor_.session_.document.effective_lock(owner,LockScope::transform))continue;
    // Unsupported primitive kinds are skipped; eligible objects in a mixed selection still get tags.
    if(const auto* primitive=candidate.find_primitive(owner);primitive&&!soft_body_available(primitive->kind)) {
      if(std::ranges::find(unavailable_kinds,primitive_kind_name(primitive->kind))==unavailable_kinds.end())
        unavailable_kinds.push_back(primitive_kind_name(primitive->kind));
      continue;
    }
    const auto problem=soft_body_eligibility(candidate,owner);
    if(!problem.empty()){reason=problem;continue;}
    auto body=candidate.physics.rigid_body(owner)?*candidate.physics.rigid_body(owner):RigidBodyIntent{};
    body.owner=owner;body.mode=RigidBodyMode::dynamic;body.collision_shape=CollisionShapeMode::soft_body;
    if(!candidate.physics.set_rigid_body(body))return {false,"Soft Body creation failed atomically"};
    ++count;
  }
  std::string unavailable;
  for(const auto name:unavailable_kinds)
    unavailable+=(unavailable.empty()?"Soft Body is not available for: ":", ")+std::string(name);
  if(!count)return {false,!unavailable.empty()?unavailable:reason.empty()?"Select an unlocked closed Curve":reason};
  if(candidate==editor_.session_.document)return {true,unavailable.empty()?"Selected Curves already have Soft Body tags":unavailable};
  auto result=editor_.structural_action("Add Soft Body",[&]{editor_.session_.document=std::move(candidate);return true;});
  if(result.ok&&!unavailable.empty())result.message=unavailable;
  return result;
}
ActionResult PhysicsCommands::add_rigid_bodies(bool make_static) {
  Document candidate = editor_.session_.document;
  std::size_t eligible{}; std::string reason;
  for (const auto& owner : editor_.session_.selection.ordered) {
    if (editor_.session_.document.effective_lock(owner, LockScope::full_branch) ||
        editor_.session_.document.effective_lock(owner, LockScope::transform)) continue;
    const auto problem = physics_eligibility(candidate, owner);
    if (!problem.empty()) { reason = problem; continue; }
    if(make_static&&particle_physics_owner(candidate,owner)){reason="Particles require Dynamic Physics bodies";continue;}
    const auto* existing = editor_.session_.document.physics.rigid_body(owner);
    if (existing && !make_static) { ++eligible; continue; }
    RigidBodyIntent body = existing ? *existing : RigidBodyIntent{};
    body.owner = owner;
    if(!existing&&candidate.find_generate_modifier(owner))body.collision_tolerance=2;
    if (make_static) {
      body.mode = RigidBodyMode::static_body;
      if(body.collision_shape==CollisionShapeMode::soft_body)body.collision_shape=CollisionShapeMode::filled_region;
    }
    if (!candidate.physics.set_rigid_body(body)) return {false, "Rigid body creation failed atomically"};
    ++eligible;
  }
  if (!eligible) return {false, reason.empty() ? "No unlocked eligible shapes selected" : reason};
  if (candidate == editor_.session_.document) return {true, "Selected shapes already have Rigid Body tags"};
  const auto result = editor_.structural_action(make_static ? "Make Static Collider" : "Add Rigid Body", [&] {
    editor_.session_.document = std::move(candidate); return true;
  });
  return {result.ok, std::to_string(eligible) + " eligible shape(s) of " + std::to_string(editor_.session_.selection.ordered.size())};
}
ActionResult PhysicsCommands::remove_rigid_bodies() {
  return editor_.structural_action("Remove Rigid Body", [&] {
    bool changed = false;
    for (const auto& owner : editor_.session_.selection.ordered)
      if (!editor_.session_.document.effective_lock(owner, LockScope::full_branch) &&
          !editor_.session_.document.effective_lock(owner, LockScope::transform))
        changed = editor_.session_.document.physics.remove_rigid_body(owner) || changed;
    return changed;
  });
}
ActionResult PhysicsCommands::edit_rigid_bodies(const std::function<void(RigidBodyIntent&)>& edit) {
  Document candidate = editor_.session_.document; std::size_t count{};
  for (const auto& owner : editor_.session_.selection.ordered) {
    const auto* body = editor_.session_.document.physics.rigid_body(owner);
    if (!body || editor_.session_.document.effective_lock(owner, LockScope::full_branch) ||
        editor_.session_.document.effective_lock(owner, LockScope::transform)) continue;
    auto value = *body; edit(value);
    if (value.owner != body->owner) return {false, "A physics edit cannot change tag ownership"};
    if(particle_physics_owner(candidate,owner)) {
      const auto* shown=editor_.session.evaluated_document().physics.rigid_body(owner);
      auto requested=shown?*shown:*body;edit(requested);
      if(value.mode!=RigidBodyMode::dynamic||value.collision_shape==CollisionShapeMode::soft_body)
        return {false,"Particles require Dynamic Filled Region or Convex Hull Physics"};
      for(const auto property:kParticlePhysicsProperties) {
        const auto before=particle_physics_value(*body,property),after=particle_physics_value(value,property);
        if(!before||!after)continue;
        const auto displayed=particle_physics_value(shown?*shown:*body,property);
        const auto submitted=particle_physics_value(requested,property);
        if(before==after&&displayed==submitted)continue;
        const auto* track=editor_.session_.document.find_base_animation_track(owner,property);
        if(track?track->enabled:editor_.timeline_.auto_key) {
          if(!candidate.upsert_animation_key(owner,std::string(property),editor_.timeline_.current_frame,*after,editor_.timeline_.default_interpolation))
            return {false,"Particle Physics key edit failed atomically"};
          if(!set_particle_physics_value(value,property,*before))return {false,"Invalid particle Physics base value"};
        }
      }
      // These controls belong to particle birth/Force intent and have no body-tag
      // authority, including when a generic tag edit is submitted programmatically.
      if(value.gravity_scale!=body->gravity_scale||value.linear_damping!=body->linear_damping||
          value.angular_damping!=body->angular_damping||value.velocity_x!=body->velocity_x||
          value.velocity_y!=body->velocity_y||value.angular_velocity!=body->angular_velocity)
        return {false,"Particle initialization and ongoing Forces own velocity, gravity and damping"};
    }
    if(value.collision_shape==CollisionShapeMode::soft_body) {
      const auto reason=soft_body_eligibility(candidate,owner);
      if(!reason.empty())return {false,reason};
    }
    if (value.enabled && !body->enabled) {
      const auto reason = physics_eligibility(candidate, owner);
      if (!reason.empty()) return {false, reason};
    }
    if (!candidate.physics.set_rigid_body(value)) return {false, "Invalid physics value; no shapes changed"};
    ++count;
  }
  if (!count) return {false, "No unlocked tagged shapes selected"};
  if (candidate == editor_.session_.document) return {true, {}};
  const auto before = editor_.snapshot(); editor_.timeline_.playing = false; editor_.session_.document = std::move(candidate); editor_.evaluate();
  if (!editor_.session_.transaction) editor_.push_history("Edit Rigid Bodies", before);
  return {true, std::to_string(count) + " eligible tagged shape(s)"};
}
ActionResult PhysicsCommands::edit_physics_world(const PhysicsWorldIntent& world) {
  const auto* board = editor_.session_.document.find_artboard(world.artboard);
  if (!board || board->locks.contains(LockScope::full_branch) ||
      board->locks.contains(LockScope::transform))
    return {false, "Artboard physics settings are locked"};
  auto candidate = editor_.session_.document;
  if (!candidate.physics.set_physics_world(world)) return {false, "Invalid physics settings"};
  if (candidate == editor_.session_.document) return {true, {}};
  const auto before = editor_.snapshot(); editor_.timeline_.playing = false; editor_.session_.document = std::move(candidate); editor_.evaluate();
  if (!editor_.session_.transaction) editor_.push_history("Edit Physics Settings", before);
  return {true, {}};
}
std::optional<PhysicsWorldIntent> PhysicsCommands::physics_world_or_default(const Uuid& artboard) const {
  const auto* board = editor_.session_.document.find_artboard(artboard);
  if (!board) return std::nullopt;
  if (const auto* existing = editor_.session_.document.physics.physics_world(artboard)) return *existing;
  PhysicsWorldIntent world;
  world.artboard = artboard;
  world.origin = {board->width / 2, board->height / 2};
  world.start_frame = editor_.session_.document.timeline(artboard).playback_start;
  return world;
}
std::vector<Uuid> PhysicsCommands::physics_world_targets() const {
  std::vector<Uuid> result;
  for (const auto& owner : editor_.session_.selection.ordered) {
    const auto artboard = editor_.session_.document.owning_artboard(owner);
    if (artboard && std::ranges::find(result, artboard->id) == result.end()) result.push_back(artboard->id);
  }
  if (result.empty() && editor_.session_.document.find_artboard(editor_.session_.active_artboard_id)) result.push_back(editor_.session_.active_artboard_id);
  return result;
}
ActionResult PhysicsCommands::edit_physics_multithreading(const std::vector<Uuid>& artboards, bool enabled) {
  auto candidate = editor_.session_.document;
  std::vector<Uuid> edited;
  for (const auto& id : artboards) {
    const auto* board = editor_.session_.document.find_artboard(id);
    if (!board) return {false, "Invalid artboard; no physics settings changed"};
    if (board->locks.contains(LockScope::full_branch) || board->locks.contains(LockScope::transform) ||
        std::ranges::find(edited, id) != edited.end()) continue;
    edited.push_back(id);
    if (!editor_.session_.document.physics.physics_world(id) && enabled == PhysicsWorldIntent{}.multithreading) continue;
    auto world = *physics_world_or_default(id);
    world.multithreading = enabled;
    if (!candidate.physics.set_physics_world(world)) return {false, "Invalid physics settings; no artboards changed"};
  }
  if (edited.empty()) return {false, "No unlocked artboard physics settings selected"};
  if (candidate == editor_.session_.document) return {true, {}};
  const auto before = editor_.snapshot(); editor_.timeline_.playing = false; editor_.session_.document = std::move(candidate); editor_.evaluate();
  if (!editor_.session_.transaction) editor_.push_history("Edit Physics Multithreading", before);
  return {true, {}};
}
ActionResult PhysicsCommands::edit_fracture_property(std::string_view property,AnimationValue value) {
  if(!fracture_property(property))return {false,"Unknown Breakable property"};
  auto candidate=editor_.session_.document;std::size_t count{};
  for(const auto& owner:editor_.properties.animation_property_targets(property)) {
    const auto* source=candidate.physics.rigid_body(owner);
    if(!source||particle_physics_owner(candidate,owner))continue;
    auto body=*source;
    if(!set_fracture_value(body.fracture,property,value))return {false,"Invalid Breakable value"};
    const auto* track=editor_.session_.document.find_base_animation_track(owner,property);
    if(track?track->enabled:editor_.timeline_.auto_key) {
      if(!candidate.upsert_animation_key(owner,std::string(property),editor_.timeline_.current_frame,
          *fracture_value(body.fracture,property),editor_.timeline_.default_interpolation))
        return {false,"Breakable key edit failed atomically"};
    } else if(!candidate.physics.set_rigid_body(body))return {false,"Breakable edit failed atomically"};
    ++count;
  }
  if(!count)return {false,"No unlocked Rigid Bodies selected"};
  if(candidate==editor_.session_.document)return {true,{}};
  const auto before=editor_.snapshot();editor_.timeline_.playing=false;editor_.session_.document=std::move(candidate);editor_.evaluate();
  if(!editor_.session_.transaction)editor_.push_history("Edit Breakable",before);
  return {true,{}};
}
ActionResult PhysicsCommands::edit_physics_number(std::string_view property, double value) {
  if(const auto* field=soft_body_number(property)) {
    if(!std::isfinite(value)||value<field->minimum||value>field->maximum)return {false,"Invalid Soft Body material value"};
    auto candidate=editor_.session_.document;std::size_t count{};
    for(const auto& owner:editor_.properties.animation_property_targets(property)) {
      const auto* source=candidate.physics.rigid_body(owner);
      if(!source||source->collision_shape!=CollisionShapeMode::soft_body)continue;
      const auto* track=editor_.session_.document.find_base_animation_track(owner,property);
      if(track?track->enabled:editor_.timeline_.auto_key) {
        if(!candidate.upsert_animation_key(owner,std::string(property),editor_.timeline_.current_frame,value,editor_.timeline_.default_interpolation))
          return {false,"Soft Body key edit failed atomically"};
      } else {
        auto body=*source;body.*field->member=value;
        if(!candidate.physics.set_rigid_body(body))return {false,"Soft Body material edit failed atomically"};
      }
      ++count;
    }
    if(!count)return {false,"No unlocked Soft Bodies selected"};
    if(candidate==editor_.session_.document)return {true,{}};
    const auto before=editor_.snapshot();editor_.timeline_.playing=false;editor_.session_.document=std::move(candidate);editor_.evaluate();
    if(!editor_.session_.transaction)editor_.push_history("Edit Soft Body Material",before);
    return {true,{}};
  }
  const bool scale = property == "physics.gravity_scale";
  if (!scale && property != "physics.world.gravity_x" && property != "physics.world.gravity_y")
    return {false, "Unsupported animated physics property"};
  if (!std::isfinite(value) || std::abs(value) > (scale ? 10 : 100))
    return {false, "Physics value is outside the supported range"};
  auto candidate = editor_.session_.document; std::size_t count{};
  // World gravity edits the active artboard's settings, creating them on first use.
  if (!scale) if (const auto world = physics_world_or_default(editor_.session_.active_artboard_id);
                  world && !candidate.physics.physics_world(world->artboard) && !candidate.physics.set_physics_world(*world))
    return {false, "Invalid physics settings"};
  for (const auto& owner : editor_.properties.animation_property_targets(property)) {
    if (!animatable_property_type(candidate, owner, property)) continue;
    if (scale && editor_.session_.document.physics.rigid_body(owner)->mode != RigidBodyMode::dynamic) continue;
    const auto* track = editor_.session_.document.find_container_animation_track(owner, property);
    if (track ? track->enabled : editor_.timeline_.auto_key) {
      if (!candidate.upsert_animation_key(owner, std::string(property), editor_.timeline_.current_frame, value,
          editor_.timeline_.default_interpolation)) return {false, "Gravity key edit failed atomically"};
    } else if (scale) {
      auto body = *candidate.physics.rigid_body(owner); body.gravity_scale = value;
      if (!candidate.physics.set_rigid_body(body)) return {false, "Invalid gravity scale"};
    } else {
      auto world = *candidate.physics.physics_world(owner);
      (property == "physics.world.gravity_x" ? world.gravity_x : world.gravity_y) = value;
      if (!candidate.physics.set_physics_world(world)) return {false, "Invalid gravity"};
    }
    ++count;
  }
  if (!count) return {false, "No unlocked eligible gravity targets"};
  if (candidate == editor_.session_.document) return {true, {}};
  const auto before = editor_.snapshot(); editor_.timeline_.playing = false; editor_.session_.document = std::move(candidate); editor_.evaluate();
  if (!editor_.session_.transaction) editor_.push_history("Edit Physics Gravity", before);
  return {true, std::to_string(count) + " eligible gravity target(s)"};
}
ActionResult PhysicsCommands::edit_physics_wall(std::size_t side, bool on) {
  if (side >= kPhysicsWalls.size()) return {false, "Unknown physics wall"};
  const Uuid board = editor_.session_.active_artboard_id;
  const auto* artboard = editor_.session_.document.find_artboard(board);
  auto world = physics_world_or_default(board);
  if (!artboard || !world) return {false, "No active artboard"};
  if (artboard->locks.contains(LockScope::full_branch) || artboard->locks.contains(LockScope::transform))
    return {false, "Artboard physics settings are locked"};
  auto candidate = editor_.session_.document;
  // The first edit creates the settings, so a key has a world to address.
  if (!candidate.physics.physics_world(board) && !candidate.physics.set_physics_world(*world))
    return {false, "Invalid physics settings"};
  const auto property = std::string(kPhysicsWalls[side]);
  const auto* track = editor_.session_.document.find_base_animation_track(board, property);
  if (track ? track->enabled : editor_.timeline_.auto_key) {
    if (!candidate.upsert_animation_key(board, property, editor_.timeline_.current_frame, AnimationValue{std::in_place_type<bool>, on},
        editor_.timeline_.default_interpolation)) return {false, "Wall key edit failed atomically"};
  } else {
    world->walls[side] = on;
    if (!candidate.physics.set_physics_world(*world)) return {false, "Invalid physics settings"};
  }
  if (candidate == editor_.session_.document) return {true, {}};
  const auto before = editor_.snapshot(); editor_.timeline_.playing = false; editor_.session_.document = std::move(candidate); editor_.evaluate();
  if (!editor_.session_.transaction) editor_.push_history("Edit Physics Walls", before);
  return {true, {}};
}
ActionResult PhysicsCommands::reset_simulation() {
  editor_.timeline_.playing = false; editor_.evaluation_.evaluator().reset_physics();
  editor_.evaluation_.set_quality(EvaluationQuality::preview);
  if (const auto* world = editor_.session_.document.physics.physics_world(editor_.session_.active_artboard_id))
    editor_.timeline_.current_frame = std::clamp(world->start_frame, editor_.timeline.active_timeline().playback_start,
                              editor_.timeline.active_timeline().playback_end);
  editor_.evaluate(); return {true, "Simulation reset"};
}

bool PhysicsCommands::physics_mesh_visible() const noexcept { return editor_.tools_.physics_mesh_visible; }

void PhysicsCommands::set_physics_mesh_visible(bool value) noexcept { editor_.tools_.physics_mesh_visible=value; }

} // namespace vecto::core
