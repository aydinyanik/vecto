#include "vecto/core/automation_physics.hpp"
#include "automation_command_scope.hpp"
#include "automation_physics_names.hpp"
#include "automation_physics_solvers.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/particle_physics.hpp"
#include "vecto/core/particles_3d.hpp"
#include "vecto/core/physics.hpp"
#include "vecto/core/physics_bake_intent.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/physics_constraint_channels.hpp"
#include "vecto/core/physics_evaluation.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/physics_motor.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <unordered_map>

// API-027 (docs/slices/API-027-physics.md): body tags, body/world/force/joint settings, force targets, Reset
// Simulation and Unbake through the desktop's PhysicsCommands. The explicit IDs become each command's selection
// context; several values are one native command each, merged into one step; the caller's selection is restored.
// API-041's Rope and FLIP Fluid/Granular edits are planned by automation_physics_solvers.cpp and run the same way.
namespace vecto::core {
namespace {
namespace names = physics_names;
using Ids = std::unordered_map<std::string_view, Uuid>;
using Step = std::function<ActionResult()>;
LifecycleRefusal refuse(std::string code, std::string message) { return {std::move(code), std::move(message)}; }

Ids node_index(const Document& document) {
  Ids nodes;  // untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  return nodes;
}
bool locked(const Document& document, const Uuid& id) {
  return document.effective_lock(id, LockScope::full_branch) || document.effective_lock(id, LockScope::transform);
}
bool in_range(const double* value, double low, double high) { return value && std::isfinite(*value) && *value >= low && *value <= high; }
bool integral(const double* value) { return value && std::floor(*value) == *value; }
}  // namespace

PhysicsEditReceipt AutomationCommands::edit_physics(const AutomationState& expected, const PhysicsEditRequest& request) {
  auto& session = editor_.session_;
  auto& physics = editor_.physics;
  PhysicsEditReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  using Kind = PhysicsEditKind;
  const auto kind = request.kind;
  const auto& document = session.document;
  auto& refused = receipt.refused;
  const auto per = [&](const Uuid& id, const char* code) { refused.push_back({std::string(id.text()), {}, code}); };
  const auto bad = [&](const std::string& name, const char* code) { refused.push_back({{}, name, code}); };
  if (request.targets.size() > kPhysicsTargets || request.values.size() > kPhysicsValues)
    return finish(refuse("limit_exceeded", "Name at most 64 targets and 32 values"));
  const bool valued = kind == Kind::body_values || kind == Kind::world || kind == Kind::force_values || kind == Kind::joint_values;
  if (valued && request.values.empty()) return finish(refuse("limit_exceeded", "Name 1 to 32 values"));
  if (kind != Kind::world && kind != Kind::reset && kind != Kind::force_targets && request.targets.empty())
    return finish(refuse("limit_exceeded", "Name 1 to 64 targets"));

  const auto nodes = node_index(document);
  std::vector<Uuid> ids;
  for (const auto& name : request.targets) {
    const auto found = nodes.find(name);
    if (found == nodes.end()) refused.push_back({name, {}, "not_found"});
    else if (std::ranges::find(ids, found->second) != ids.end()) refused.push_back({name, {}, "duplicate"});
    else ids.push_back(found->second);
  }
  std::vector<Uuid> context = ids;
  std::vector<Step> steps;
  if (physics_solvers::solver_kind(kind))
    if (auto refusal = physics_solvers::plan(editor_, request, ids, refused, steps)) return finish(std::move(refusal));
  const auto edit_bodies = [&](std::function<void(RigidBodyIntent&)> edit) {
    steps.push_back([&physics, edit = std::move(edit)] { return physics.edit_rigid_bodies(edit); });
  };
  for (const auto& id : ids) {
    const auto* body = document.physics.rigid_body(id);
    switch (kind) {
      case Kind::add_bodies:
        if (locked(document, id)) per(id, "locked");
        else if (!physics_eligibility(document, id).empty() || (request.flag && particle_physics_owner(document, id)))
          per(id, "not_eligible");
        break;
      case Kind::add_soft_bodies: {
        const auto* primitive = document.find_primitive(id);
        if (locked(document, id)) per(id, "locked");
        else if (!soft_body_eligibility(document, id).empty() || (primitive && !soft_body_available(primitive->kind)))
          per(id, "not_eligible");
        break;
      }
      case Kind::remove_bodies: case Kind::body_values:
        if (!body) per(id, "not_body");
        else if (locked(document, id)) per(id, "locked");
        break;
      case Kind::unbake:
        if (!document.physics.physics_bake(id)) per(id, "not_baked");
        else if (locked(document, id)) per(id, "locked");
        break;
      case Kind::force_values:
        if (!document.physics.find_physics_force(id)) per(id, "not_force");
        else if (document.effective_lock(id, LockScope::transform)) per(id, "locked");
        break;
      case Kind::joint_values:
        if (!document.physics.find_physics_constraint(id)) per(id, "not_joint");
        else if (document.effective_lock(id, LockScope::transform)) per(id, "locked");
        break;
      case Kind::force_targets: break;
      case Kind::world: case Kind::reset: break;
      default: break;  // API-041 solver kinds are validated by physics_solvers::plan
    }
  }

  switch (kind) {
    case Kind::add_bodies: steps.push_back([&physics, made_static = request.flag] { return physics.add_rigid_bodies(made_static); }); break;
    case Kind::add_soft_bodies: steps.push_back([&physics] { return physics.add_soft_bodies(); }); break;
    case Kind::remove_bodies: steps.push_back([&physics] { return physics.remove_rigid_bodies(); }); break;
    case Kind::unbake: steps.push_back([&physics] { return physics.unbake_physics(); }); break;
    case Kind::reset: steps.push_back([&physics] { return physics.reset_simulation(); }); break;
    case Kind::body_values:
      for (const auto& [name, value] : request.values) {
        const auto* number = std::get_if<double>(&value);
        const auto* flag = std::get_if<bool>(&value);
        const auto* token = std::get_if<std::string>(&value);
        if (name == "physics.mode" || name == "physics.collision_shape") {
          const bool mode = name == "physics.mode";
          const auto index = token ? mode ? names::index_of(names::kModes, *token) : names::index_of(names::kShapes, *token)
                                   : std::nullopt;
          if (!index) { bad(name, "invalid_value"); continue; }
          if (mode) edit_bodies([m = static_cast<RigidBodyMode>(*index)](RigidBodyIntent& b) { b.mode = m; });
          else edit_bodies([s = static_cast<CollisionShapeMode>(*index)](RigidBodyIntent& b) {
            b.collision_shape = s;
            if (s == CollisionShapeMode::soft_body) b.mode = RigidBodyMode::dynamic;  // the inspector's rule
          });
        } else if (const auto index = names::index_of(names::kBodyFlags, name)) {
          if (!flag) { bad(name, "invalid_value"); continue; }
          static constexpr bool RigidBodyIntent::*kFlags[]{&RigidBodyIntent::enabled, &RigidBodyIntent::fixed_rotation,
                                                           &RigidBodyIntent::allow_sleep, &RigidBodyIntent::bullet};
          edit_bodies([member = kFlags[*index], v = *flag](RigidBodyIntent& b) { b.*member = v; });
        } else if (fracture_property(name)) {
          AnimationValue typed;
          const auto* fracture = fracture_number(name);
          if (name == kFractureEnabled && flag) typed = *flag;
          else if (name == kFracturePattern && token && parse_fracture_pattern(*token)) typed = *token;
          else if (fracture && in_range(number, fracture->minimum, fracture->maximum) && (!fracture->integral || integral(number)))
            typed = fracture->integral ? AnimationValue{std::in_place_type<std::int64_t>, static_cast<std::int64_t>(*number)}
                                       : AnimationValue{*number};
          else { bad(name, "invalid_value"); continue; }
          steps.push_back([&physics, name, typed] { return physics.edit_fracture_property(name, typed); });
        } else if (const auto found = std::ranges::find(kPhysicsNumbers, std::string_view(name), &PhysicsNumber::id);
                   found != kPhysicsNumbers.end()) {
          if (!in_range(number, found->minimum, found->maximum)) { bad(name, "invalid_value"); continue; }
          if (found->member == &RigidBodyIntent::gravity_scale || soft_body_number(name))
            steps.push_back([&physics, name, v = *number] { return physics.edit_physics_number(name, v); });
          else edit_bodies([member = found->member, v = *number](RigidBodyIntent& b) { b.*member = v; });
        } else bad(name, "unknown_property");
      }
      break;
    case Kind::world: {
      const auto* board = request.artboard.empty() ? document.find_artboard(session.active_artboard_id) : nullptr;
      if (!request.artboard.empty())
        for (const auto& candidate : document.artboards())
          if (candidate.id.text() == request.artboard) board = &candidate;
      if (!board) { refused.push_back({request.artboard, {}, "not_found"}); break; }
      if (board->locks.contains(LockScope::full_branch) || board->locks.contains(LockScope::transform)) per(board->id, "locked");
      const auto artboard = board->id;
      const bool active = artboard == session.active_artboard_id;
      for (const auto& [name, value] : request.values) {
        const auto* number = std::get_if<double>(&value);
        const auto* flag = std::get_if<bool>(&value);
        const auto wall = std::ranges::find(kPhysicsWalls, std::string_view(name));
        if (name == "physics.world.gravity_x" || name == "physics.world.gravity_y" || wall != kPhysicsWalls.end()) {
          if (!active) return finish(refuse("not_active", "Gravity and walls key the active artboard's world; activate it first"));
          if (wall != kPhysicsWalls.end()) {
            if (!flag) { bad(name, "invalid_value"); continue; }
            steps.push_back([&physics, side = static_cast<std::size_t>(wall - kPhysicsWalls.begin()), v = *flag] {
              return physics.edit_physics_wall(side, v);
            });
          } else if (!in_range(number, -100, 100)) bad(name, "invalid_value");
          else steps.push_back([&physics, name, v = *number] { return physics.edit_physics_number(name, v); });
        } else if (name == "physics.world.multithreading") {
          if (!flag) { bad(name, "invalid_value"); continue; }
          steps.push_back([&physics, artboard, v = *flag] { return physics.edit_physics_multithreading({artboard}, v); });
        } else if (name == "physics.world.units_per_meter" || name == "physics.world.start_frame" ||
                   name == "physics.world.tick_rate" || name == "physics.world.substeps") {
          const bool scale = name == "physics.world.units_per_meter";
          if (!in_range(number, scale ? 1e-6 : -1e9, 1e9) || (!scale && !integral(number)) ||
              (!scale && name != "physics.world.start_frame" && *number < 1)) { bad(name, "invalid_value"); continue; }
          steps.push_back([&physics, artboard, name, v = *number] {
            auto world = *physics.physics_world_or_default(artboard);  // created by an earlier value of this edit
            if (name == "physics.world.units_per_meter") world.units_per_meter = v;
            else if (name == "physics.world.start_frame") world.start_frame = static_cast<std::int32_t>(v);
            else if (name == "physics.world.tick_rate") world.tick_rate = static_cast<std::uint32_t>(v);
            else world.substeps = static_cast<std::uint32_t>(v);
            return physics.edit_physics_world(world);
          });
        } else bad(name, "unknown_property");
      }
      context.clear();
      break;
    }
    case Kind::force_values:
      for (const auto& [name, value] : request.values) {
        const auto* number = std::get_if<double>(&value);
        const auto* flag = std::get_if<bool>(&value);
        const auto* token = std::get_if<std::string>(&value);
        if (name == kForceKind) {
          const auto index = token ? names::index_of(names::kForces, *token) : std::nullopt;
          if (!index) { bad(name, "invalid_value"); continue; }
          steps.push_back([&physics, v = static_cast<std::int64_t>(*index)] {
            return physics.edit_force_property(kForceKind, AnimationValue{std::in_place_type<std::int64_t>, v});
          });
        } else if (const auto index = names::index_of(names::kForceFlags, name)) {
          if (!flag) { bad(name, "invalid_value"); continue; }
          steps.push_back([&physics, local = *index == 1, v = *flag] {
            return physics.edit_physics_forces([&](PhysicsForceIntent& f) { (local ? f.local_direction : f.all_bodies) = v; });
          });
        } else if (std::ranges::find(kForceProperties, std::string_view(name)) != kForceProperties.end()) {
          bool valid = number != nullptr;
          for (const auto& id : ids)
            if (const auto* force = document.physics.find_physics_force(id)) {
              const auto [low, high] = force_range(force->kind, name);
              valid = valid && in_range(number, low, high);
            }
          if (!valid) { bad(name, "invalid_value"); continue; }
          steps.push_back([&physics, name, v = *number] { return physics.edit_force_property(name, v); });
        } else bad(name, "unknown_property");
      }
      break;
    case Kind::force_targets: {
      const auto found = nodes.find(request.force);
      const auto* force = found == nodes.end() ? nullptr : document.physics.find_physics_force(found->second);
      if (!force) { refused.push_back({request.force, {}, found == nodes.end() ? "not_found" : "not_force"}); break; }
      if (document.effective_lock(force->id, LockScope::transform)) per(force->id, "locked");
      for (const auto& id : ids) {
        // API-029: 3D Particle Systems and Particle Groups are force targets too (the Targets picker's rule).
        if (!document.physics.rigid_body(id) && !is_particle_3d_target(document, id)) per(id, "not_body");
        else if (document.owning_artboard(id) != document.owning_artboard(force->id)) per(id, "wrong_artboard");
      }
      std::vector<ForceTarget> targets;
      for (const auto& id : ids) {
        const auto kept = std::ranges::find(force->targets, id, &ForceTarget::owner);
        targets.push_back(kept != force->targets.end() ? *kept : ForceTarget{id});
      }
      steps.push_back([&physics, targets = std::move(targets)] {
        return physics.edit_physics_forces([&](PhysicsForceIntent& f) { f.targets = targets; });
      });
      context = {force->id};
      break;
    }
    case Kind::joint_values:
      for (const auto& [name, value] : request.values) {
        const auto* number = std::get_if<double>(&value);
        const auto* flag = std::get_if<bool>(&value);
        const auto* token = std::get_if<std::string>(&value);
        const auto joints = [&](const std::function<bool(const PhysicsConstraintIntent&)>& applies) {
          bool all = true;
          for (const auto& id : ids)
            if (const auto* joint = document.physics.find_physics_constraint(id); joint && !applies(*joint)) {
              refused.push_back({std::string(id.text()), name, "wrong_kind"});
              all = false;
            }
          return all;
        };
        const auto edit = [&](std::function<void(PhysicsConstraintIntent&)> change) {
          steps.push_back([&physics, change = std::move(change)] { return physics.edit_physics_constraints(change); });
        };
        if (std::ranges::find(kMotorProperties, std::string_view(name)) != kMotorProperties.end()) {
          if (!joints([](const auto& j) { return supports_motor(j.settings.kind); })) continue;
          bool valid = number != nullptr;
          for (const auto& id : ids)
            if (const auto* joint = document.physics.find_physics_constraint(id)) {
              const auto [low, high] = motor_range(joint->settings.kind, name);
              valid = valid && in_range(number, low, high);
            }
          if (!valid) { bad(name, "invalid_value"); continue; }
          steps.push_back([&physics, name, v = *number] { return physics.edit_motor_number(name, v); });
        } else if (std::ranges::find(kConstraintNumbers, std::string_view(name)) != kConstraintNumbers.end()) {
          if (!joints([&](const auto& j) { return constraint_number(j, name) != nullptr; })) continue;
          const auto [low, high] = constraint_range(name);
          if (!in_range(number, low, high)) { bad(name, "invalid_value"); continue; }
          steps.push_back([&physics, name, v = *number] { return physics.edit_constraint_property(name, v); });
        } else if (std::ranges::find(kConstraintFlags, std::string_view(name)) != kConstraintFlags.end()) {
          if (!flag) { bad(name, "invalid_value"); continue; }
          steps.push_back([&physics, name, v = *flag] { return physics.edit_constraint_property(name, v); });
        } else if (const auto index = names::index_of(names::kJointFlags, name)) {
          if (!flag) { bad(name, "invalid_value"); continue; }
          edit([lower = *index == 0, v = *flag](PhysicsConstraintIntent& c) { (lower ? c.limits_enabled : c.collide_connected) = v; });
        } else if (const auto angle = names::index_of(names::kJointAngles, name)) {
          if (!in_range(number, -36000, 36000)) { bad(name, "invalid_value"); continue; }
          edit([lower = *angle == 0, v = *number](PhysicsConstraintIntent& c) { (lower ? c.lower_angle : c.upper_angle) = v; });
        } else if (name == names::kJointMotorMode) {
          const auto mode = token ? names::index_of(names::kMotorModes, *token) : std::nullopt;
          if (!mode) { bad(name, "invalid_value"); continue; }
          if (!joints([](const auto& j) { return supports_motor(j.settings.kind); })) continue;
          edit([m = static_cast<MotorMode>(*mode)](PhysicsConstraintIntent& c) { c.motor.mode = m; });
        } else if (const auto setting = names::index_of(names::kJointSettings, name)) {
          if (!in_range(number, 0, 1e6)) { bad(name, "invalid_value"); continue; }
          static constexpr double ConstraintSettings::*kSettings[]{&ConstraintSettings::rest_length, &ConstraintSettings::maximum_length,
                                                                   &ConstraintSettings::frequency, &ConstraintSettings::damping};
          edit([member = kSettings[*setting], v = *number](PhysicsConstraintIntent& c) { c.settings.*member = v; });
        } else bad(name, "unknown_property");
      }
      break;
    default: break;  // API-041 solver kinds were planned above
  }
  if (!refused.empty()) return finish(refuse("refused_targets", "One or more targets or values cannot be used; nothing changed"));

  AutomationCommandScope scope(editor_);
  scope.context(context);
  ActionResult result{true, {}};
  for (const auto& step : steps) {
    result = step();
    if (!result.ok) break;
  }
  const auto outcome = scope.finish(result.ok);
  if (!result.ok) return finish(refuse("operation_failed", result.message));
  receipt.committed = true;
  receipt.history_recorded = outcome.recorded;
  receipt.label = outcome.label;
  receipt.message = result.message;
  return finish();
}
}  // namespace vecto::core
