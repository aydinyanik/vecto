#include "physics_constraint_motion.hpp"

#include "vecto/core/animation.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/frame_document.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/object_constraint_pass.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
// A node graph's Write Property node that sets a transform channel of `node`.
std::string graph_writer(const Document& doc, const std::unordered_set<Uuid>& nodes) {
  if (!doc.has_node_graphs()) return {};
  for (const auto& owner : graph_objects(doc))
    for (const auto& authored : doc.object_of(owner)->node_graphs) {
      const auto* enabled = doc.find_raw_only_animation_track(owner, graph_enabled_property(authored.id));
      if (!authored.enabled && (!enabled || !enabled->enabled)) continue;
      for (const auto& node : resolved_graph_settings(authored).nodes) {
        if (node.kind != PropertyGraphNodeKind::write_property) continue;
        const auto target = resolve_graph_reference(doc, owner, node.reference);
        if (!target || !nodes.contains(*target)) continue;
        for (std::size_t port = 0; port < std::min(node.inputs.size(), node.input_properties.size()); ++port)
          if (node.inputs[port] && node.input_properties[port].starts_with("transform."))
            return "A node graph on " + std::string(doc.name_of(owner)) + " moves " + std::string(doc.name_of(*target));
      }
    }
  return {};
}

// Other bodies keep the rules of the frame pass: Dynamic ones hold `dynamic` (the
// previous step's artboard pose), Static ones and unfollowable Kinematic ones report on
// their tags. Followed bodies are solved here, so they have no pose.
std::vector<std::optional<AffineTransform>> solve_motion(Document& work, const Document& authored,
    const Uuid& artboard, double tick_rate, double frame, std::span<const CollisionBody> bodies,
    std::span<const std::optional<AffineTransform>> dynamic, std::stop_token stop) {
  // A cancellable run is a background lane: it waits for the footage timing until it is cancelled.
  const bool background = stop.stop_possible();
  std::vector<std::optional<AffineTransform>> result(bodies.size());
  const auto* board = work.find_artboard(artboard);
  const auto board_inverse = board ? inverse(affine_from(board->transform)) : std::nullopt;
  if (!board_inverse) throw std::runtime_error("Constrained Kinematic artboard transform is singular");
  const auto board_matrix = affine_from(board->transform);
  std::vector<ConstraintPhysicsBody> physics;
  std::vector<Uuid> owners;
  for (std::size_t i = 0; i < bodies.size(); ++i) {
    const auto& body = bodies[i];
    if (body.cloner || body.rope || body.soft_body || body.particle_system || body.loom_pin) continue;
    if (body.constraint_motion) owners.push_back(body.intent.owner);
    ConstraintPhysicsBody entry{body.intent.owner, body.intent.mode, std::nullopt, artboard, tick_rate,
                                body.constraint_problem};
    if (i < dynamic.size() && dynamic[i] && !body.constraint_motion) entry.pose = compose(board_matrix, *dynamic[i]);
    physics.push_back(std::move(entry));
  }
  EvalContext fields;
  fields.authored = &authored;
  fields.sampled = &work;
  fields.frame = frame;
  std::vector<Uuid> changed;
  (void)solve_object_constraints(work, fields, {}, changed,
                                 {.bodies = physics, .owners = owners, .final_quality = background, .stop = stop});
  for (std::size_t i = 0; i < bodies.size(); ++i)
    if (bodies[i].constraint_motion)
      if (const auto world = work.world_matrix(bodies[i].intent.owner)) result[i] = compose(*board_inverse, *world);
  return result;
}

// Samples only the closure's tracks: nothing else moves the followed bodies.
PhysicsConstraintMotionSampler make_sampler(std::shared_ptr<const Document> snapshot, std::vector<Uuid> closure,
                                            Uuid artboard, double tick_rate) {
  return [snapshot = std::move(snapshot), closure = std::move(closure), artboard = std::move(artboard), tick_rate](
             double frame, std::span<const CollisionBody> bodies,
             std::span<const std::optional<AffineTransform>> dynamic, std::stop_token stop) {
    if (stop.stop_requested()) return std::vector<std::optional<AffineTransform>>(bodies.size());
    auto work = sampled_owners_at_frame(*snapshot, frame, closure).scratch();
    // A cancellable run is a background lane (the physics worker, a bake): like the export and the
    // playback cache, its Track tags wait for the footage's timing analysis, so a simulated tick never
    // keeps a "timing pending" pose. The synchronous fallback on the caller's thread never waits.
    return solve_motion(work, *snapshot, artboard, tick_rate, frame, bodies, dynamic, stop);
  };
}

// The rigid part (rotation and translation) of an artboard matrix.
AffineTransform rigid(const AffineTransform& m) {
  const double angle = std::atan2(m.b, m.a), c = std::cos(angle), s = std::sin(angle);
  return {c, s, -s, c, m.tx, m.ty};
}
}  // namespace

ConstraintMotionClosure constraint_motion_closure(const Document& doc, const Uuid& body) {
  ConstraintMotionClosure result;
  std::unordered_set<Uuid> seen;
  std::vector<Uuid> pending{body};
  const auto reach = [&](const Uuid& id) { if (!id.empty()) pending.push_back(id); };
  while (!pending.empty()) {
    const auto id = pending.back();
    pending.pop_back();
    std::size_t depth{};
    for (auto cursor = std::optional{id}; cursor && depth < 4096 && !doc.find_artboard(*cursor);
         cursor = doc.parent_of(*cursor), ++depth) {
      if (!seen.insert(*cursor).second) break;  // its ancestors were reached with it
      result.nodes.push_back(*cursor);
      if (bone_of(doc, *cursor)) result.constrained = true;
      const auto* stack = doc.object_constraints.find(*cursor);
      if (!stack || stack->tags.empty()) continue;
      result.constrained = true;
      for (const auto& tag : stack->tags) {
        for (const auto& target : tag.targets) reach(target.object);
        reach(tag.ik.end_bone);
        reach(tag.ik.end_target);
        reach(tag.ik.bend_target);
      }
      if (const auto* layers = field_layers(doc, *cursor))
        for (const auto& layer : *layers) reach(layer.field_id);
    }
  }
  if (result.constrained) result.graph_writer = graph_writer(doc, seen);
  if (!result.graph_writer.empty())
    result.problem = result.graph_writer + "; the collider follows this body's own animation instead";
  return result;
}

void append_constraint_motion(const Document& authored, const Document& start, PhysicsDefinition& definition,
                              std::string& warning) {
  auto& bodies = definition.bodies;
  std::unordered_set<Uuid> closure;
  for (auto& body : bodies) {
    if (body.intent.mode != RigidBodyMode::kinematic || body.cloner || body.rope || body.soft_body ||
        body.particle_system || body.loom_pin)
      continue;
    auto found = constraint_motion_closure(authored, body.intent.owner);
    if (!found.constrained) continue;
    if (!found.problem.empty()) {
      body.constraint_problem = std::move(found.problem);
      continue;
    }
    body.constraint_motion = true;
    closure.insert(found.nodes.begin(), found.nodes.end());
  }
  if (closure.empty()) return;
  const auto report = [&](const CollisionBody& body, std::string_view reason) {
    if (!warning.empty()) warning += '\n';
    warning += std::string(authored.name_of(body.intent.owner)) + ": " + std::string(reason);
  };
  // Start where the constraints put the body: move the collider rigidly to that pose.
  // Dynamic bodies hold their initial pose, as at the first physics step.
  std::vector<std::optional<AffineTransform>> dynamic(bodies.size());
  for (std::size_t i = 0; i < bodies.size(); ++i)
    if (bodies[i].intent.mode == RigidBodyMode::dynamic) dynamic[i] = bodies[i].initial;
  Document posed = start;
  const auto placed = solve_motion(posed, authored, definition.world.artboard, double(definition.world.tick_rate),
                                   definition.world.start_frame, bodies, dynamic, {});  // the frame pass's rule
  for (std::size_t i = 0; i < bodies.size(); ++i) {
    auto& body = bodies[i];
    if (!body.constraint_motion) continue;
    if (!placed[i]) {
      body.constraint_motion = false;
      report(body, "Constrained start pose could not be solved; the collider follows its own animation");
      continue;
    }
    const auto from = inverse(rigid(body.initial));
    if (!from) continue;
    auto delta = compose(rigid(*placed[i]), *from);
    body.initial = compose(delta, body.initial);
    delta.tx = delta.ty = 0;  // colliders are relative to the body origin
    for (auto& piece : body.pieces)
      for (auto& point : piece) point = transform_point(delta, point);
    for (auto& corner : body.corners) corner = transform_point(delta, corner);
    if (body.capsule)
      for (auto& end : *body.capsule) end = transform_point(delta, end);
  }
  auto& input = definition.constraint_motion_input;
  auto encoded = DocumentCodec::encode(authored);
  const auto bytes = encoded.size();
  if (bytes > kPhysicsDefinitionBudgetBytes / 8)
    throw std::runtime_error("Constrained Kinematic inputs exceed the physics snapshot budget");
  // A Step key in the closure may jump the body; the worker compares both sides.
  for (const auto& track : authored.raw_only_animation_tracks())
    if (track.enabled && closure.contains(track.owner))
      for (std::size_t i = 1; i < track.keys.size(); ++i)
        if (track.keys[i - 1].interpolation == AnimationInterpolation::step &&
            track.keys[i - 1].value != track.keys[i].value)
          input.step_frames.push_back(track.keys[i].frame);
  std::ranges::sort(input.step_frames);
  input.step_frames.erase(std::unique(input.step_frames.begin(), input.step_frames.end()), input.step_frames.end());
  // The snapshot, its per-tick working copy and their containers.
  input.retained_bytes = bytes * 8 + input.step_frames.size() * sizeof(double);
  input.source_key = std::make_shared<const std::string>(std::move(encoded));
  input.make_sampler = [document = std::make_shared<const Document>(authored),
                        nodes = std::vector<Uuid>(closure.begin(), closure.end()), artboard = definition.world.artboard,
                        tick_rate = double(definition.world.tick_rate)] { return make_sampler(document, nodes, artboard, tick_rate); };
}

std::vector<ConstraintPhysicsBody> constraint_physics_bodies(
    const Document& sampled, std::span<const PhysicsDefinition> definitions, std::span<const PhysicsPose> poses) {
  std::vector<ConstraintPhysicsBody> result;
  std::unordered_map<Uuid, const PhysicsPose*> posed;
  for (const auto& pose : poses) posed.emplace(pose.owner, &pose);
  for (const auto& definition : definitions) {
    const auto* board = sampled.find_artboard(definition.world.artboard);
    if (!board) continue;
    const auto board_matrix = affine_from(board->transform);
    for (const auto& body : definition.bodies) {
      if (body.cloner || body.rope || body.soft_body || body.particle_system || body.loom_pin) continue;
      auto& entry = result.emplace_back(ConstraintPhysicsBody{body.intent.owner, body.intent.mode, std::nullopt,
                                                              definition.world.artboard,
                                                              double(definition.world.tick_rate),
                                                              body.constraint_problem});
      if (const auto found = posed.find(body.intent.owner); found != posed.end())
        entry.pose = compose(board_matrix, found->second->artboard_matrix);
    }
  }
  return result;
}
}  // namespace vecto::core
