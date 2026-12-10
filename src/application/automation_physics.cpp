#include "vecto/core/automation_physics.hpp"
#include "automation_physics_names.hpp"
#include "automation_physics_solvers.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/physics.hpp"
#include "vecto/core/physics_bake.hpp"
#include "vecto/core/physics_bake_intent.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/physics_constraint_channels.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/physics_motor.hpp"

#include <algorithm>
#include <unordered_map>

// API-027 (docs/slices/API-027-physics.md): physics worlds, bodies, forces and joints of explicit targets or
// artboards; force and joint creation through API-006's flow; the plan and commit of a bake whose preparation runs
// on a desktop worker (the Bake / Re-bake dialog's path).
namespace vecto::core {
namespace {
namespace names = physics_names;
using Ids = std::unordered_map<std::string_view, Uuid>;
LifecycleRefusal refuse(std::string code, std::string message) { return {std::move(code), std::move(message)}; }

Ids node_index(const Document& document) {
  Ids nodes;  // untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  return nodes;
}
std::vector<Uuid> resolve(const Ids& index, std::span<const std::string> names, std::vector<PropertyTargetRefusal>& refused) {
  std::vector<Uuid> ids;
  for (const auto& name : names) {
    const auto found = index.find(name);
    if (found == index.end()) refused.push_back({name, {}, "not_found"});
    else if (std::ranges::find(ids, found->second) != ids.end()) refused.push_back({name, {}, "duplicate"});
    else ids.push_back(found->second);
  }
  return ids;
}
std::optional<std::string> text_of(const std::optional<Uuid>& id) {
  return id ? std::optional<std::string>(std::string(id->text())) : std::nullopt;
}

PhysicsBodyView body_view(const Document& document, const RigidBodyIntent& body) {
  PhysicsBodyView view;
  view.owner = body.owner.text();
  view.mode = names::kModes[static_cast<std::size_t>(body.mode)];
  view.collision_shape = names::kShapes[static_cast<std::size_t>(body.collision_shape)];
  view.enabled = body.enabled;
  view.fixed_rotation = body.fixed_rotation;
  view.allow_sleep = body.allow_sleep;
  view.bullet = body.bullet;
  view.breakable = body.fracture.enabled;
  view.fracture_pattern = fracture_pattern_name(body.fracture.pattern);
  for (const auto& number : kPhysicsNumbers) view.numbers.emplace_back(number.id, body.*number.member);
  view.settings_link = text_of(body.settings_link);
  if (const auto* bake = document.physics.physics_bake(body.owner)) {
    view.baked = true;
    view.bake_stale = bake->stale;
    view.bake_first = bake->first;
    view.bake_last = bake->last;
  }
  return view;
}
PhysicsForceView force_view(const PhysicsForceIntent& force) {
  PhysicsForceView view;
  view.id = force.id.text();
  view.name = force.name;
  view.kind = names::kForces[static_cast<std::size_t>(force.kind)];
  view.enabled = force.enabled;
  view.all_bodies = force.all_bodies;
  view.local_direction = force.local_direction;
  for (std::size_t i = 0; i < kForceProperties.size(); ++i)
    view.numbers.emplace_back(kForceProperties[i], *force_number_at(force, i));
  for (const auto& target : force.targets)
    view.targets.push_back({std::string(target.owner.text()),
                            std::string(names::kApplications[static_cast<std::size_t>(target.application)]),
                            target.multiplier});
  for (const auto& id : force.exclusions) view.exclusions.emplace_back(id.text());
  view.fields = force.fields.size();
  return view;
}
PhysicsJointView joint_view(const PhysicsConstraintIntent& joint) {
  PhysicsJointView view;
  view.id = joint.id.text();
  view.name = joint.name;
  view.kind = names::kJoints[static_cast<std::size_t>(joint.settings.kind)];
  view.enabled = joint.enabled;
  view.a = text_of(joint.a.owner);
  view.b = text_of(joint.b.owner);
  view.cloner = text_of(joint.cloner);
  auto& values = view.values;
  if (supports_motor(joint.settings.kind))
    for (const auto property : kMotorProperties) values.emplace_back(property, *motor_number(joint.motor, property));
  for (const auto property : kConstraintNumbers)
    if (const auto* number = constraint_number(joint, property)) values.emplace_back(property, *number);
  for (const auto property : kConstraintFlags) values.emplace_back(property, *constraint_flag(joint, property));
  values.emplace_back(names::kJointFlags[0], joint.limits_enabled);
  values.emplace_back(names::kJointFlags[1], joint.collide_connected);
  values.emplace_back(names::kJointAngles[0], joint.lower_angle);
  values.emplace_back(names::kJointAngles[1], joint.upper_angle);
  values.emplace_back(names::kJointMotorMode, std::string(names::kMotorModes[static_cast<std::size_t>(joint.motor.mode)]));
  const auto& s = joint.settings;
  const double settings[]{s.rest_length, s.maximum_length, s.frequency, s.damping};
  for (std::size_t i = 0; i < names::kJointSettings.size(); ++i) values.emplace_back(names::kJointSettings[i], settings[i]);
  return view;
}
}  // namespace

PhysicsDescribeResult AutomationCommands::describe_physics(std::span<const std::string> targets,
                                                           std::span<const std::string> artboards) const {
  PhysicsDescribeResult result;
  result.state = state();
  const auto& session = editor_.session_;
  if (!session.document_open) { result.refusal = refuse("document_closed", "No document is open"); return result; }
  if (targets.size() > kPhysicsTargets || artboards.size() > kPhysicsTargets) {
    result.refusal = refuse("limit_exceeded", "Describe at most 64 targets or artboards");
    return result;
  }
  if (!targets.empty() && !artboards.empty()) {
    result.refusal = refuse("invalid_request", "Name targets or artboards, not both");
    return result;
  }
  const auto& document = session.document;
  std::vector<const ArtboardIntent*> boards;
  const auto add_board = [&](const ArtboardIntent* board) {
    if (board && std::ranges::find(boards, board) == boards.end()) boards.push_back(board);
  };
  std::vector<Uuid> ids;
  if (!targets.empty()) {
    ids = resolve(node_index(document), targets, result.refused);
    for (const auto& id : ids) add_board(document.owning_artboard(id));
  } else if (artboards.empty()) {
    add_board(document.find_artboard(session.active_artboard_id));
  } else {
    for (const auto& name : artboards) {
      const auto found = std::ranges::find_if(document.artboards(), [&](const auto& board) { return board.id.text() == name; });
      if (found == document.artboards().end()) result.refused.push_back({name, {}, "not_found"});
      else add_board(&*found);
    }
  }
  if (!result.refused.empty()) { result.refusal = refuse("refused_targets", "One or more IDs do not exist"); return result; }
  for (const auto* board : boards) {
    const auto world = editor_.physics.physics_world_or_default(board->id);
    if (!world) continue;
    auto& view = result.worlds.emplace_back();
    view.artboard = board->id.text();
    view.active = board->id == session.active_artboard_id;
    view.authored = document.physics.physics_world(board->id) != nullptr;
    view.gravity_x = world->gravity_x;
    view.gravity_y = world->gravity_y;
    view.units_per_meter = world->units_per_meter;
    view.start_frame = world->start_frame;
    view.tick_rate = world->tick_rate;
    view.substeps = world->substeps;
    view.multithreading = world->multithreading;
    view.walls = world->walls;
    view.origin = world->origin;
  }
  const auto listed = [&](const Uuid& id) {
    if (!targets.empty()) return std::ranges::find(ids, id) != ids.end();
    const auto* board = document.owning_artboard(id);
    return board && std::ranges::find(boards, board) != boards.end();
  };
  std::size_t count{};
  const auto room = [&] {
    if (count++ < kPhysicsDescribed) return true;
    result.truncated = true;
    return false;
  };
  for (const auto& body : document.physics.rigid_bodies())
    if (listed(body.owner) && room()) result.bodies.push_back(body_view(document, body));
  for (const auto& force : document.physics.physics_forces())
    if (listed(force.id) && room()) result.forces.push_back(force_view(force));
  for (const auto& joint : document.physics.physics_constraints())
    if (listed(joint.id) && room()) result.joints.push_back(joint_view(joint));
  physics_solvers::describe(document, listed, room, result);  // API-041: Rope, FLIP Fluid and Granular tags
  return result;
}

HierarchyReceipt AutomationCommands::create_physics_object(const AutomationState& expected, const CreateRequest& request) {
  std::function<ActionResult(CreationMode)> run;
  const std::string_view kind = request.kind;
  if (kind.starts_with("force.")) {
    if (const auto index = names::index_of(names::kForces, kind.substr(6)))
      run = [&, force = static_cast<ForceKind>(*index)](CreationMode mode) { return editor_.physics.create_force(force, mode); };
  } else if (kind.starts_with("joint.")) {
    if (const auto index = names::index_of(names::kJoints, kind.substr(6)))
      run = [&, joint = static_cast<ConstraintKind>(*index)](CreationMode mode) {
        return editor_.physics.create_constraint(joint, mode);
      };
  }
  return create_in_context(expected, request, false, run);
}

PhysicsBakePlan AutomationCommands::plan_physics_bake(const AutomationState& expected, const PhysicsBakeRequest& request) const {
  PhysicsBakePlan plan;
  plan.state = state();
  if (auto refusal = edit_precondition(expected)) { plan.refusal = std::move(refusal); return plan; }
  if (request.targets.empty() || request.targets.size() > kPhysicsTargets) {
    plan.refusal = refuse("limit_exceeded", "Bake 1 to 64 targets");
    return plan;
  }
  if (request.first > request.last ||
      static_cast<std::int64_t>(request.last) - request.first + 1 > static_cast<std::int64_t>(kPhysicsBakeFrames)) {
    plan.refusal = refuse("limit_exceeded", "Bake a range of 1 to 3600 frames with first <= last");
    return plan;
  }
  const auto& document = editor_.session_.document;
  const auto ids = resolve(node_index(document), request.targets, plan.refused);
  for (const auto& id : ids)
    if (document.effective_lock(id, LockScope::full_branch) || document.effective_lock(id, LockScope::transform))
      plan.refused.push_back({std::string(id.text()), {}, "locked"});
  if (!plan.refused.empty()) { plan.refusal = refuse("refused_targets", "One or more targets cannot be baked; nothing changed"); return plan; }
  const PhysicsBakeOptions options{request.first, request.last, request.replace};
  const auto info = preview_physics_bake(document, ids, options);
  if (!info.error.empty()) { plan.refusal = refuse("not_eligible", info.error); return plan; }
  if (!info.conflicts.empty() && !request.replace) {
    std::string lines = "Existing keys conflict with the bake; pass replace to overwrite them:";
    for (std::size_t i = 0; i < info.conflicts.size() && i < 8; ++i) lines += "\n" + info.conflicts[i];
    plan.refusal = refuse("conflicts", lines);
    return plan;
  }
  plan.selection = ids;
  plan.owners = info.owners;
  plan.first = request.first;
  plan.last = request.last;
  plan.replace = request.replace;
  plan.keys = info.keys;
  plan.replaced_keys = info.replaced_keys;
  return plan;
}

PhysicsEditReceipt AutomationCommands::commit_physics_bake(const AutomationState& planned, PhysicsBakeResult&& result) {
  PhysicsEditReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(planned)) return finish(std::move(refusal));
  if (result.cancelled) return finish(refuse("cancelled", "The bake was cancelled; nothing changed"));
  const auto history = editor_.session_.history_revision;
  const auto outcome = editor_.physics.commit_physics_bake(std::move(result));
  if (!outcome.ok) return finish(refuse("operation_failed", outcome.message));
  receipt.committed = true;
  receipt.history_recorded = editor_.session_.history_revision != history;
  if (receipt.history_recorded && !editor_.session_.undo.empty()) receipt.label = editor_.session_.undo.back().label;
  receipt.message = outcome.message;
  return finish();
}
}  // namespace vecto::core
