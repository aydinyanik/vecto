#include "vecto/core/object_constraint_pass.hpp"

#include "constraint_frame.hpp"
#include "landmark_constraint.hpp"
#include "object_constraint_kinds.hpp"
#include "effector_field_evaluator.hpp"
#include "rig_pose_solver.hpp"
#include "vecto/core/attachment.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/layout.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/physics.hpp"
#include "vecto/core/rig_binding.hpp"
#include "vecto/core/track_constraint.hpp"
#include "vecto/core/tracking_stabilization.hpp"
#include "vecto_runtime_rig/rig_math.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace vecto::core {

// Writes the frame's evaluation-only mappings and Bone length factors (a Document friend).
class ObjectConstraintMappings final {
 public:
  static ConstraintFrame of(Document& document) {
    auto& state = document.frame_state_.write();
    state.rig.clear();
    state.rig_stretch.clear();
    state.rig_depth.clear();
    return {document, state.rig, state.rig_stretch};
  }
  // Landmark tags: a 3-D node's Z offset in its input space (accumulates over its tags).
  static void depth(Document& document, const Uuid& id, double dz) { document.frame_state_.write().rig_depth[id] += dz; }
  static const std::unordered_map<Uuid, double>& depths(const Document& document) { return document.frame_state_.get().rig_depth; }
  static void fold(Document& document, const Uuid& id, const AffineTransform& delta) {
    auto& rig = document.frame_state_.write().rig;
    const auto found = rig.find(id);
    rig[id] = found == rig.end() ? delta : compose(found->second, delta);
  }
};

void fold_rig_mapping(Document& document, const Uuid& id, const AffineTransform& delta) {
  ObjectConstraintMappings::fold(document, id, delta);
}

namespace {
constexpr double kRadians = std::numbers::pi / 180.0;
constexpr double kEpsilon = 1e-12;

using Channels = ConstraintPose;
Channels channels_of(const AffineTransform& m, Point pivot) noexcept { return constraint_pose(m, pivot); }
AffineTransform trs(Point position, double degrees, Point scale) noexcept {
  const double c = std::cos(degrees * kRadians), s = std::sin(degrees * kRadians);
  return {c * scale.x, s * scale.x, -s * scale.y, c * scale.y, position.x, position.y};
}
// The frame-space change taking `from` channels to `to`, preserving the incoming shear.
std::optional<AffineTransform> channel_delta(const Channels& from, const Channels& to) {
  if (std::abs(from.scale.x) <= kEpsilon || std::abs(from.scale.y) <= kEpsilon) return std::nullopt;
  const auto inverse_from = inverse(trs(from.position, from.rotation, from.scale));
  if (!inverse_from) return std::nullopt;
  return compose(trs(to.position, to.rotation, to.scale), *inverse_from);
}
// GAME-020: blending and Strength are runtime/rig functions, shared with the game runtime.
namespace rig = vecto_runtime::rig;
rig::Pose pose_of(const Channels& c) noexcept { return {{c.position.x, c.position.y}, c.rotation, {c.scale.x, c.scale.y}}; }
Channels channels_of(const rig::Pose& p) noexcept { return {{p.position.x, p.position.y}, p.rotation, {p.scale.x, p.scale.y}}; }

struct Candidate final {
  Channels channels;
  double weight{};
};
// Weighted mean: rotation unwrapped around the first candidate, scale in log space per sign.
Channels blend(const std::vector<Candidate>& candidates) {
  std::vector<rig::Candidate> shared;
  shared.reserve(candidates.size());
  for (const auto& candidate : candidates) shared.push_back({pose_of(candidate.channels), candidate.weight});
  return channels_of(rig::blend(shared));
}

bool inside(const Document& document, const Uuid& node, const Uuid& ancestor) {
  std::size_t depth{};
  for (auto cursor = std::optional{node}; cursor && depth < 4096; cursor = document.parent_of(*cursor), ++depth)
    if (*cursor == ancestor) return true;
  return false;
}

std::string tick_text(double rate) {
  std::ostringstream text;
  text << "1/" << (std::abs(rate - std::round(rate)) < 1e-9 ? std::round(rate) : rate) << " s";
  return text.str();
}

struct Pass final {
  Pass(Document& document, const EvalContext& eval, const ConstraintPassOptions& options)
      : doc(document), fields(eval), frame(ObjectConstraintMappings::of(document)), solver(frame),
        overrides(options.overrides), secondaries(options.secondary), curves(eval, document),
        tracks(document, eval.frame, eval.authored, options.final_quality, eval.shutter_center, options.stop) {
    for (const auto& stack : document.object_constraints.all()) stacks.emplace(stack.owner, &stack);
    for (const auto& body : options.bodies) bodies.emplace(body.owner, &body);
    prepare_chains();
    // Bone limits and manual stretch frames read only their own Bone: they are the
    // incoming pose of every tag.
    solver.apply_bones();
  }

  Document& doc;
  const EvalContext& fields;
  ConstraintFrame frame;
  RigPoseSolver solver;
  std::span<const ConstraintStrengthOverride> overrides;
  std::span<const ConstraintSecondaryOffset> secondaries;
  ConstraintCurves curves;
  TrackConstraintLookup tracks;  // Track tags: per-pass tracker, time and fit lookups
  std::unordered_map<Uuid, const ObjectConstraints*> stacks;
  std::unordered_map<Uuid, const ConstraintPhysicsBody*> bodies;
  std::unordered_set<Uuid> pinned;
  std::unordered_map<Uuid, std::string> chain_problems;  // IK Chain tag -> structural problem
  enum class State : std::uint8_t { pending, solving, done };
  std::unordered_map<Uuid, State> states;
  ObjectConstraintResult result;

  AffineTransform local(const Uuid& id) const { return frame.local(id); }
  std::optional<AffineTransform> parent_world(const Uuid& id) { return frame.parent_world(id); }
  std::optional<AffineTransform> world(const Uuid& id) { return frame.world(id); }
  std::optional<double> forced(const Uuid& tag) const {
    const auto found = std::ranges::find(overrides, tag, &ConstraintStrengthOverride::tag);
    return found == overrides.end() ? std::nullopt : std::optional{std::clamp(found->strength, 0.0, 1.0)};
  }

  // Structural IK and Spring Chain problems, found once per frame; solvable IK chains
  // claim their Bones' limits (a Spring Chain keeps them in its incoming pose).
  void prepare_chains() {
    std::unordered_map<Uuid, int> roots, owned;
    for (const auto& stack : doc.object_constraints.all())
      for (const auto& tag : stack.tags)
        if (constraint_kind_is_chain(tag.kind)) {
          ++roots[stack.owner];
          for (const auto& bone : constraint_chain_bones(doc, stack.owner, tag)) ++owned[bone];
        }
    const auto count = [](const auto& counts, const Uuid& id) {
      const auto found = counts.find(id);
      return found == counts.end() ? 0 : found->second;
    };
    for (const auto& stack : doc.object_constraints.all())
      for (const auto& tag : stack.tags) {
        if (!constraint_kind_is_chain(tag.kind)) continue;
        const bool ik = tag.kind == ObjectConstraintKind::ik_chain;
        std::string problem;
        auto bones = constraint_chain_bones(doc, stack.owner, tag);
        if (count(roots, stack.owner) > 1) problem = "This Bone already owns a chain";
        else if (std::ranges::any_of(bones, [&](const Uuid& bone) { return count(owned, bone) > 1; }))
          problem = "Another chain already owns these bones";
        else if (ik) problem = rig_chain_route_problem(doc, stack.owner, tag.ik);
        else if (!bone_of(doc, stack.owner)) problem = "Spring Chain tags belong on a Bone";
        else if (bones.empty())
          problem = "The End Bone must be a descendant Bone of the root, linked through Bones (ordinary Groups may "
                    "sit between them), at most 64 Bones";
        // The chain reads the Groups and Bones between its ends before their own tags could run.
        if (problem.empty() && !tag.ik.end_bone.empty())
          for (auto node = doc.parent_of(tag.ik.end_bone); node && *node != stack.owner; node = doc.parent_of(*node))
            if (stacks.contains(*node)) { problem = "A Bone or Group between the chain ends has constraint tags"; break; }
        if (!problem.empty()) chain_problems.emplace(tag.id, std::move(problem));
        else if (ik && (tag.enabled || forced(tag.id))) solver.add_chain(bones);
      }
  }
  // Enabled deformers other than Rig Bindings over `node`.
  bool other_deformers(const Uuid& node) const {
    for (std::optional<Uuid> at = node; at; at = doc.parent_of(*at))
      if (const auto* children = doc.children_of(*at))
        for (const auto& child : *children)
          if (const auto* bend = doc.find_bend(child); bend && bend->enabled && bend->kind != DeformerKind::rig_binding)
            return true;
    return false;
  }
  Point origin(const Uuid& id) const {
    const auto* transform = doc.transform_of(id);
    return transform ? transform->origin : Point{};
  }

  // Solves every constrained owner at or above `node`. False when a cycle was met.
  bool resolve(const Uuid& node) {
    bool complete = true;
    std::size_t depth{};
    for (auto cursor = std::optional{node}; cursor && depth < 4096; cursor = doc.parent_of(*cursor), ++depth)
      if (stacks.contains(*cursor)) complete &= solve(*cursor);
      else pin(*cursor);
    return complete;
  }

  const ConstraintPhysicsBody* body_of(const Uuid& id) const {
    const auto found = bodies.find(id);
    return found == bodies.end() ? nullptr : found->second;
  }

  // A simulated body holds its pose whatever its ancestors' constraints do.
  void pin(const Uuid& id) {
    const auto* body = body_of(id);
    if (!body || !body->pose || !pinned.insert(id).second) return;
    if (const auto parent = doc.parent_of(id)) (void)resolve(*parent);
    const auto current = world(id);
    const auto current_inverse = current ? inverse(*current) : std::nullopt;
    if (current_inverse) (void)prepend_world(id, compose(*body->pose, *current_inverse));
  }

  // The Dynamic body `id` is, or is inside, in `world`.
  const ConstraintPhysicsBody* dynamic_source(const Uuid& id, const Uuid& world) const {
    std::size_t depth{};
    for (auto cursor = std::optional{id}; cursor && depth < 4096; cursor = doc.parent_of(*cursor), ++depth)
      if (const auto* body = body_of(*cursor); body && body->mode == RigidBodyMode::dynamic && body->world == world)
        return body;
    return nullptr;
  }

  // The owner's world is parent ∘ layout ∘ bounds ∘ mapping ∘ transform; prepend the
  // world change inside the mapping: mapping' = Q⁻¹ ∘ delta ∘ Q ∘ mapping.
  bool prepend_world(const Uuid& owner, const AffineTransform& delta) {
    const auto parent = parent_world(owner);
    const auto* transform = doc.transform_of(owner);
    if (!parent || !transform) return false;
    const auto* mapping = doc.rig_mapping(owner);
    const auto inner = mapping ? compose(*mapping, affine_from(*transform)) : affine_from(*transform);
    const auto attached = attachment_local_matrix(doc, owner);
    AffineTransform bounds;
    bounds.tx = attached.tx - inner.tx;
    bounds.ty = attached.ty - inner.ty;
    const auto q = compose(compose(*parent, layout_input_matrix(doc, owner)), bounds);
    const auto q_inverse = inverse(q);
    if (!q_inverse) return false;
    frame.set(owner, compose(compose(compose(*q_inverse, delta), q), mapping ? *mapping : AffineTransform{}));
    return true;
  }

  // Attach on bound artwork: solves the Bones of every binding deforming `node` before
  // the pin is placed. False on a cycle (a driver Bone attached to its own artwork).
  bool resolve_drivers(const Uuid& node) {
    bool complete = resolve(node);
    for (const auto& binding : rig_bindings_over(doc, node))
      if (const auto* bend = doc.find_bend(binding))
        for (const auto& bone : bend->rig_binding.route) complete &= resolve(bone.bone);
    return complete;
  }

  bool solve(const Uuid& owner) {
    auto& state = states[owner];
    if (state == State::done) return true;
    if (state == State::solving) return false;
    state = State::solving;
    bool complete = true;
    if (const auto parent = doc.parent_of(owner)) complete = resolve(*parent);
    pin(owner);
    const auto* stack = stacks.at(owner);
    const auto generator = constraint_generator_owner(doc, owner);
    for (const auto& tag : stack->tags) apply(*stack, tag, generator, complete);
    states[owner] = State::done;
    return complete;
  }

  // The Field layers driving `tag`'s Strength.
  std::vector<FieldAssignment> strength_layers(const ObjectConstraints& stack, const ConstraintTag& tag) const {
    const auto* layers = field_layers(doc, stack.owner);
    if (!layers || layers->empty()) return {};
    // Only explicit Strength layers: an all-attributes layer never engages constraints.
    auto explicit_layers = *layers;
    for (auto& layer : explicit_layers) std::erase(layer.target_properties, std::string("*"));
    return field_layers_for_target(explicit_layers, constraint_tag_address(tag.id, kConstraintStrength));
  }

  // Strength Field sources are dependencies like targets. False when a cycle was met;
  // a disabled or preview-forced tag samples no Field, so it has no such dependency.
  bool resolve_strength_fields(const ObjectConstraints& stack, const ConstraintTag& tag) {
    if (!tag.enabled || forced(tag.id)) return true;
    bool complete = true;
    for (const auto& layer : strength_layers(stack, tag)) {
      if (layer.kind != FieldLayerKind::source || layer.field_id.empty()) continue;
      if (!inside(doc, layer.field_id, stack.owner)) {
        complete &= resolve(layer.field_id);
        continue;
      }
      // A Field inside the owner samples relative to its incoming pose; only constrained
      // objects between them are dependencies.
      std::size_t depth{};
      for (auto cursor = std::optional{layer.field_id}; cursor && *cursor != stack.owner && depth < 4096;
           cursor = doc.parent_of(*cursor), ++depth)
        if (stacks.contains(*cursor)) complete &= solve(*cursor);
        else pin(*cursor);
    }
    return complete;
  }

  double strength(const ObjectConstraints& stack, const ConstraintTag& tag, const AffineTransform& incoming) {
    const auto address = constraint_tag_address(tag.id, kConstraintStrength);
    const auto relevant = strength_layers(stack, tag);
    if (relevant.empty()) return tag.strength;
    // resolve_strength_fields already solved the Field sources.
    const auto owner_inverse = inverse(incoming);
    if (!owner_inverse) return tag.strength;
    const auto sampler = prepare_field_stack_sampler(fields, doc, *owner_inverse, relevant);
    const double value = sampler.evaluate(tag.strength, origin(stack.owner), 0, {}, {}, address).weighted();
    return std::isfinite(value) ? std::clamp(value, 0.0, 1.0) : tag.strength;
  }

  // An IK Chain tag: its targets resolve first, then the chain solve blends by Strength.
  RigChainResult chain(const ObjectConstraints& stack, const ConstraintTag& tag, const AffineTransform& incoming,
                       ConstraintTagState& state, bool& complete) {
    RigChainResult chain;
    chain.tag = tag.id;
    chain.root = stack.owner;
    chain.end = tag.ik.end_bone;
    chain.bones = rig_chain_bones(doc, stack.owner, tag.ik.end_bone);
    if (const auto found = chain_problems.find(tag.id); found != chain_problems.end()) {
      chain.problem = found->second;
      return chain;
    }
    bool cyclic{};
    for (const auto* target : {&tag.ik.end_target, &tag.ik.bend_target})
      if (!target->empty() && !resolve(*target)) cyclic = true;
    if (!resolve_strength_fields(stack, tag)) cyclic = true;
    if (cyclic) {
      complete = false;
      chain.problem = "Dependency cycle: a target depends on this chain";
      return chain;
    }
    const auto forced_strength = forced(tag.id);
    state.strength = forced_strength ? *forced_strength : tag.enabled ? strength(stack, tag, incoming) : 0.0;
    if (state.strength <= 0) {
      // prepare_chains left the limits of an enabled (or forced) chain's Bones to the solve.
      if (tag.enabled || forced_strength) solver.limited_chain(chain);
      else solver.direct_chain(chain);
      return chain;
    }
    solver.solve_chain(stack.owner, tag.ik, state.strength, chain);
    state.applied = chain.problem.empty();
    return chain;
  }

  // A Spring Chain tag: its history result turns and stretches the chain's Bones by Strength.
  void spring_chain(const ObjectConstraints& stack, const ConstraintTag& tag, const AffineTransform& incoming,
                    ConstraintTagState& state) {
    if (const auto found = chain_problems.find(tag.id); found != chain_problems.end()) {
      state.problem = found->second;
      return;
    }
    const auto forced_strength = forced(tag.id);
    if (!tag.enabled && !forced_strength) return;
    const auto found = std::ranges::find(secondaries, tag.id, &ConstraintSecondaryOffset::tag);
    // Without a history result (previews, the history sampler) the tag passes through.
    if (found == secondaries.end()) return;
    RigChainResult chain;
    chain.tag = tag.id;
    chain.root = stack.owner;
    chain.end = tag.ik.end_bone.empty() ? stack.owner : tag.ik.end_bone;
    chain.bones = constraint_chain_bones(doc, stack.owner, tag);
    state.strength = forced_strength ? *forced_strength : strength(stack, tag, incoming);
    // The simulation turns in the artboard, or in the root's parent space (Parent).
    double orientation = 1;
    if (tag.space == ObjectConstraintSpace::local)
      if (const auto parent = parent_world(stack.owner)) orientation = parent->a * parent->d - parent->b * parent->c < 0 ? -1 : 1;
    solver.offset_chain(found->chain_rotations, found->chain_stretches, orientation, state.strength, chain);
    state.problem = chain.problem;
    state.applied = chain.problem.empty() && !chain.direct;
    if (const auto solved = world(stack.owner)) {
      state.solved = *solved;
      state.pivot = transform_point(*solved, origin(stack.owner));
    }
    result.chains.push_back(std::move(chain));
  }

  void apply(const ObjectConstraints& stack, const ConstraintTag& tag, const std::optional<Uuid>& generator,
             bool& complete) {
    const auto& owner = stack.owner;
    // Resolving targets solves other owners first, which publish their own states:
    // keep this one local until the tag is done.
    struct Published final {
      std::vector<ConstraintTagState>& tags;
      ConstraintTagState state;
      ~Published() { tags.push_back(std::move(state)); }
    } published{result.tags, {}};
    auto& state = published.state;
    state.owner = owner;
    state.tag = tag.id;
    const auto fail = [&](std::string problem) { state.problem = std::move(problem); };
    const auto incoming = world(owner);
    if (!incoming) return fail("The object has no world transform");
    state.incoming = state.solved = *incoming;
    state.pivot = transform_point(*incoming, origin(owner));
    if (tag.kind == ObjectConstraintKind::poses) return;  // blended before the pass (rig_pose_layer)
    if (generator) return fail("Transform is managed by " + std::string(doc.name_of(*generator)));
    const auto* body = body_of(owner);
    if (body && body->mode == RigidBodyMode::dynamic)
      return fail("The simulation moves this Dynamic body; connect bodies with physics joints, or set it to Kinematic");
    if (body && body->mode == RigidBodyMode::static_body)
      return fail("Static bodies do not move; set the Rigid Body to Kinematic to follow constraints");
    if (body && constraint_kind_is_chain(tag.kind))
      return fail("A rigid body cannot own a chain; constrain a Kinematic child of the Bone instead");
    if (body && !body->problem.empty()) return fail(body->problem);
    // The simulation already follows a Kinematic body's tags; publish them without reapplying.
    const bool simulated = body && body->pose;
    if (tag.kind == ObjectConstraintKind::ik_chain) {
      result.chains.push_back(chain(stack, tag, *incoming, state, complete));
      state.problem = result.chains.back().problem;
      if (const auto solved = world(owner)) {
        state.solved = *solved;
        state.pivot = transform_point(*solved, origin(owner));
      }
      return;
    }
    if (!resolve_strength_fields(stack, tag)) {
      complete = false;
      return fail("Dependency cycle: a Strength Field depends on this object");
    }
    if (tag.kind == ObjectConstraintKind::spring_chain) return spring_chain(stack, tag, *incoming, state);
    if (tag.kind == ObjectConstraintKind::stabilize) return stabilize(stack, tag, *incoming, state, simulated);
    if (tag.kind == ObjectConstraintKind::landmark) return landmark(stack, tag, *incoming, state, simulated);
    // Resolve targets first; their worlds are final once resolved.
    std::vector<std::pair<const ConstraintTarget*, AffineTransform>> resolved;
    const auto* board = doc.owning_artboard(owner);
    const bool targeted = constraint_kind_has_targets(tag.kind);
    bool missing{}, cyclic{};
    // Disabled tags and zero-weight targets pass the incoming pose through: they are no dependency.
    const bool active = tag.enabled || forced(tag.id);
    for (const auto& target : tag.targets) {
      auto& shown = state.targets.emplace_back();
      shown.target = target.id;
      if (target.object.empty() || !doc.transform_of(target.object) || doc.find_artboard(target.object) ||
          doc.owning_artboard(target.object) != board || inside(doc, target.object, owner)) {
        missing = true;
        continue;
      }
      const bool dependency = active && target.weight > 0;
      if (dependency && !resolve(target.object)) { cyclic = true; complete = false; continue; }
      if (tag.kind == ObjectConstraintKind::attach) {
        const auto* bound = target.pin ? &target.pin->part : target.selection.empty() ? nullptr : &target.object;
        const auto bindings = rig_bindings_over(doc, bound ? *bound : target.object);
        if (bound) {
          // The bindings would deform an owner inside the artwork a second time.
          for (const auto& binding : bindings)
            if (const auto artwork = doc.parent_of(binding); artwork && inside(doc, owner, *artwork))
              return fail("The object is inside the bound artwork; move it out to attach it");
          if (dependency && !resolve_drivers(*bound)) { cyclic = true; complete = false; continue; }
          if (other_deformers(*bound)) shown.note = "Only Rig Bindings move the pin; other deformers are ignored";
        } else if (!bindings.empty()) {
          shown.note = "Set Offset to pin the object to the bound artwork";
        }
      }
      const auto target_world = world(target.object);
      if (!target_world) { missing = true; continue; }
      shown.pivot = transform_point(*target_world, origin(target.object));
      shown.valid = true;
      if (body && body->mode == RigidBodyMode::kinematic)
        if (dynamic_source(target.object, body->world))
          shown.note = "Simulated target: followed one physics step behind (" + tick_text(body->tick_rate) + ")";
      if (target.weight > 0) resolved.emplace_back(&target, *target_world);
    }
    if (cyclic) return fail("Dependency cycle: a target depends on this object");
    if (targeted && missing && resolved.empty())
      return fail(std::ranges::all_of(tag.targets, [](const auto& target) { return target.object.empty(); })
                      ? (tag.kind == ObjectConstraintKind::track ? "Pick a track" : "Pick a target")
                      : "The target is inside this object or on another artboard");
    const auto forced_strength = forced(tag.id);
    if ((!tag.enabled && !forced_strength) || (targeted && resolved.empty())) return;
    const ConstraintSecondaryOffset* secondary{};
    if (constraint_kind_has_history(tag.kind)) {
      const auto found = std::ranges::find(secondaries, tag.id, &ConstraintSecondaryOffset::tag);
      // Without a history result (previews, the history sampler) the tag passes through.
      if (found == secondaries.end()) return;
      if (simulated) {
        state.note = "Kinematic colliders do not follow Spring or Delay";
        return;
      }
      secondary = &*found;
    }

    // Channels are copied in world space, or in the parent's space for local Transform and Limit.
    const bool local_space = (tag.kind == ObjectConstraintKind::transform || tag.kind == ObjectConstraintKind::limit ||
                              tag.kind == ObjectConstraintKind::track) && tag.space == ObjectConstraintSpace::local;
    const auto parent = parent_world(owner);
    if (!parent) return fail("The parent transform is singular");
    const auto parent_inverse = inverse(*parent);
    if (!parent_inverse) return fail("The parent transform is singular");
    // World Limit ranges are artboard coordinates, free of the board's overview placement.
    const bool board_space = tag.kind == ObjectConstraintKind::limit && !local_space && board;
    const auto board_matrix = board_space ? affine_from(board->transform) : AffineTransform{};
    const auto board_inverse = inverse(board_matrix);
    if (!board_inverse) return fail("The artboard transform is singular");
    const auto frame_incoming = local_space ? compose(*parent_inverse, *incoming)
                                            : compose(*board_inverse, *incoming);
    const auto from = channels_of(frame_incoming, origin(owner));
    std::string curve_problem;
    const auto candidates = constrained_candidates(owner, tag, resolved, from, local_space,
                                                   compose(*board_inverse, *parent), secondary, state, curve_problem);
    if (candidates.empty()) {
      // A coincident Aim or Distance target keeps the incoming pose.
      if (!curve_problem.empty()) fail(std::move(curve_problem));
      return;
    }
    state.strength = forced_strength ? *forced_strength : strength(stack, tag, *incoming);
    if (state.strength <= 0) return;
    const auto constrained = blend(candidates);
    const double t = state.strength;
    const auto mask = constraint_written_channels(tag);
    // Spring and Delay keep whole turns of their history; the others take the shortest arc.
    const Channels to = channels_of(rig::apply_strength(
        pose_of(from), pose_of(constrained), {mask.position_x, mask.position_y, mask.rotation, mask.scale_x, mask.scale_y},
        t, secondary != nullptr));
    auto delta = channel_delta(from, to);
    if (!delta) return fail("The object has zero scale");
    if (local_space) delta = compose(compose(*parent, *delta), *parent_inverse);
    else if (board_space) delta = compose(compose(board_matrix, *delta), *board_inverse);
    if (simulated) {
      state.applied = true;
      state.solved = compose(*delta, *incoming);
      state.pivot = transform_point(state.solved, origin(owner));
      const auto relative = [](double a, double b) { return std::abs(a - b) > 1e-6 * std::max(1.0, std::abs(b)); };
      if (relative(to.scale.x, from.scale.x) || relative(to.scale.y, from.scale.y))
        state.note = "Kinematic bodies follow position and rotation; the collider and artwork keep their scale";
      return;
    }
    if (!prepend_world(owner, *delta)) return fail("The parent transform is singular");
    state.applied = true;
    if (const auto solved = world(owner)) {
      state.solved = *solved;
      state.pivot = transform_point(*solved, origin(owner));
    }
  }

  // Stabilize (motion-tracking.md 7): the plate moves by its tracks' inverse motion in footage-local
  // space, W' = W ∘ C, blended by Strength; its targets are the trackers inside the owner.
  void stabilize(const ObjectConstraints& stack, const ConstraintTag& tag, const AffineTransform& incoming,
                 ConstraintTagState& state, bool simulated) {
    for (const auto& target : tag.targets) {
      auto& shown = state.targets.emplace_back();
      shown.target = target.id;
      shown.valid = !target.object.empty();
    }
    // A disabled tag (not forced by a preview) costs nothing: no correction, no memo series.
    const auto forced_strength = forced(tag.id);
    if (!tag.enabled && !forced_strength) return;
    const auto correction = stabilize_correction(tracks, tag, stack.owner);
    for (const auto& [target, note] : correction.target_notes)
      for (auto& shown : state.targets)
        if (shown.target == target) { shown.note = note; shown.valid = false; }
    state.problem = correction.problem;
    state.note = correction.note;
    if (!correction.local) return;
    if (simulated) { state.note = "Simulated bodies are not stabilized"; return; }
    state.strength = forced_strength ? *forced_strength : strength(stack, tag, incoming);
    if (state.strength <= 0) return;
    const auto incoming_inverse = inverse(incoming);
    if (!incoming_inverse) { state.problem = "The object has zero scale"; return; }
    const auto delta = compose(compose(incoming, stabilize_blend(correction, state.strength)), *incoming_inverse);
    if (!prepend_world(stack.owner, delta)) { state.problem = "The parent transform is singular"; return; }
    state.applied = true;
    if (const auto solved = world(stack.owner)) {
      state.solved = *solved;
      state.pivot = transform_point(*solved, origin(stack.owner));
    }
  }

  // Landmark (motion-tracking.md 6.2; landmark_constraint.hpp): the owner's pivot on its targets'
  // weighted landmark in the aligned solved scene; XY through the mapping, Z through the depth mapping.
  void landmark(const ObjectConstraints& stack, const ConstraintTag& tag, const AffineTransform& incoming, ConstraintTagState& state,
                bool simulated) {
    const auto point = landmark_constraint_point(doc, tag, state, state.problem, state.note);
    const auto forced_strength = forced(tag.id);
    if ((!tag.enabled && !forced_strength) || !point || !state.problem.empty()) return;
    if (simulated) { state.note = "Simulated bodies do not follow landmarks"; return; }
    state.strength = forced_strength ? *forced_strength : strength(stack, tag, incoming);
    if (state.strength <= 0) return;
    const auto delta = landmark_input_delta(doc, stack.owner, *point, state.strength, state.problem);
    if (!delta) return;
    const auto* mapping = doc.rig_mapping(stack.owner);
    frame.set(stack.owner, compose(AffineTransform{1, 0, 0, 1, (*delta)[0], (*delta)[1]}, mapping ? *mapping : AffineTransform{}));
    if ((*delta)[2] != 0) ObjectConstraintMappings::depth(doc, stack.owner, (*delta)[2]);
    state.applied = true;
    if (const auto solved = world(stack.owner)) {
      state.solved = *solved;
      state.pivot = transform_point(*solved, origin(stack.owner));
    }
  }

  // Each weighted target's (or the incoming pose's) constrained channels in the tag's
  // space. Aim, Path Follow and Attach publish each target's frame for Set Offset.
  std::vector<Candidate> constrained_candidates(
      const Uuid& owner, const ConstraintTag& tag,
      const std::vector<std::pair<const ConstraintTarget*, AffineTransform>>& resolved, const Channels& from,
      bool local_space, const AffineTransform& parent, const ConstraintSecondaryOffset* secondary,
      ConstraintTagState& state, std::string& problem) {
    std::vector<Candidate> candidates;
    const auto shown = [&](const ConstraintTarget& target) -> ConstraintTargetState& {
      return *std::ranges::find(state.targets, target.id, &ConstraintTargetState::target);
    };
    const auto framed = [&](const ConstraintTarget& target, Point position, double rotation, double angle) {
      auto& entry = shown(target);
      entry.framed = true;
      entry.frame_position = position;
      entry.frame_rotation = rotation;
      entry.frame_angle = angle;
    };
    const auto& settings = tag.settings;
    const bool mirrored = from.scale.y < 0;
    switch (tag.kind) {
      case ObjectConstraintKind::limit: {
        // Unwrap about the authored rotation (plus the parent's in world space).
        const auto* transform = doc.transform_of(owner);
        double reference = transform ? transform->rotation : 0.0;
        if (!local_space) reference += channels_of(parent, {}).rotation;
        candidates.push_back({limit_pose(from, tag, reference), 1});
        break;
      }
      case ObjectConstraintKind::spring:
      case ObjectConstraintKind::delay: {
        auto to = from;
        to.position = {from.position.x + secondary->position.x, from.position.y + secondary->position.y};
        to.rotation = from.rotation + secondary->rotation;
        to.scale = {from.scale.x * secondary->scale.x, from.scale.y * secondary->scale.y};
        candidates.push_back({to, 1});
        break;
      }
      case ObjectConstraintKind::aim:
        for (const auto& [target, target_world] : resolved) {
          const auto aimed = aim_rotation(from.position, transform_point(target_world, origin(target->object)),
                                          settings.axis, mirrored);
          if (!aimed) continue;
          framed(*target, from.position, *aimed, *aimed);
          auto to = from;
          to.rotation = *aimed + target->offset_rotation;
          candidates.push_back({to, target->weight});
        }
        break;
      case ObjectConstraintKind::distance:
        for (const auto& [target, target_world] : resolved) {
          const auto placed = distance_position(from.position, transform_point(target_world, origin(target->object)), settings);
          if (!placed) continue;
          auto to = from;
          to.position = *placed;
          candidates.push_back({to, target->weight});
        }
        break;
      case ObjectConstraintKind::path_follow:
      case ObjectConstraintKind::attach:
        for (const auto& [target, target_world] : resolved) {
          std::optional<ConstraintCurveFrame> curve_frame;
          if (tag.kind == ObjectConstraintKind::attach && target->pin) {
            const auto& pin = *target->pin;
            if (const auto part_world = world(pin.part))
              curve_frame = pinned_frame(RigBindingPose(doc, pin.part), pin.point, *part_world);
            else
              problem = "The pinned artwork has no artboard space";
          } else if (tag.kind == ObjectConstraintKind::attach && !target->selection.empty()) {
            curve_frame = selection_frame(doc, target->object, target->selection, target_world,
                                    RigBindingPose(doc, target->object), problem);
          } else if (const auto* table = curves.table(target->object)) {
            curve_frame = tag.kind == ObjectConstraintKind::path_follow ? path_frame(*table, settings.progress)
                                                                  : nearest_frame(*table, from.position);
            if (!curve_frame) problem = "The target curve has no length";
          } else {
            problem = "The target has no curve to follow";
          }
          if (!curve_frame) continue;
          framed(*target, curve_frame->point, curve_rotation(from, *curve_frame, settings), curve_frame->angle);
          shown(*target).frame_stretch = curve_frame->stretch;
          candidates.push_back({curve_pose(from, *curve_frame, *target, settings), target->weight});
        }
        break;
      case ObjectConstraintKind::track: {
        std::vector<const ConstraintTarget*> targets;
        for (const auto& entry : resolved) targets.push_back(entry.first);
        for (const auto& candidate : track_constraint_candidates(tracks, tag, targets, from, local_space, parent,
                                                                 [this](const Uuid& id) { return world(id); }, state, problem))
          candidates.push_back({candidate.pose, candidate.weight});
        break;
      }
      default:
        for (const auto& [target, target_world] : resolved) {
          Channels channels;
          if (tag.kind == ObjectConstraintKind::parent) {
            channels = channels_of(compose(target_world, constraint_offset_matrix(*target)), origin(owner));
          } else {
            const auto copied = local_space ? local(target->object) : target_world;
            channels = channels_of(copied, origin(target->object));
            channels.position.x += target->offset_position.x;
            channels.position.y += target->offset_position.y;
            channels.rotation += target->offset_rotation;
            channels.scale.x *= target->offset_scale.x;
            channels.scale.y *= target->offset_scale.y;
          }
          candidates.push_back({channels, target->weight});
        }
        break;
    }
    if (!candidates.empty()) problem.clear();
    return candidates;
  }
};

bool same(const AffineTransform& a, const AffineTransform& b) noexcept {
  return a.a == b.a && a.b == b.b && a.c == b.c && a.d == b.d && a.tx == b.tx && a.ty == b.ty;
}
}  // namespace

bool has_object_constraints(const Document& document) noexcept { return !document.object_constraints.all().empty(); }

ObjectConstraintResult solve_object_constraints(Document& sampled, const EvalContext& fields,
                                                const ObjectConstraintResult& previous, std::vector<Uuid>& changed,
                                                const ConstraintPassOptions& options) {
  Pass pass(sampled, fields, options);
  if (options.owners.empty()) {
    for (const auto& stack : sampled.object_constraints.all()) (void)pass.solve(stack.owner);
    for (const auto& body : options.bodies) pass.pin(body.owner);
  } else {
    for (const auto& owner : options.owners) (void)pass.resolve(owner);
  }
  auto& result = pass.result;
  result.mapped.assign(pass.frame.rig.begin(), pass.frame.rig.end());
  result.stretched.assign(pass.frame.rig_stretch.begin(), pass.frame.rig_stretch.end());
  std::unordered_set<Uuid> marked(changed.begin(), changed.end());
  const auto mark = [&](const Uuid& id) { if (marked.insert(id).second) changed.push_back(id); };
  for (const auto& [id, before] : previous.mapped) {
    const auto* now = pass.frame.mapping(id);
    if (!now || !same(*now, before)) mark(id);
  }
  std::unordered_set<Uuid> mapped_before;
  for (const auto& [id, before] : previous.mapped) mapped_before.insert(id);
  for (const auto& [id, mapping] : result.mapped) if (!mapped_before.contains(id)) mark(id);
  // Bound artwork reads each Bone's length factor, which a mapping-less end Bone
  // does not otherwise report.
  std::unordered_map<Uuid, double> stretched_before(previous.stretched.begin(), previous.stretched.end());
  for (const auto& [id, lambda] : result.stretched) {
    const auto old = stretched_before.find(id);
    if (old == stretched_before.end() ? lambda != 1 : old->second != lambda) mark(id);
  }
  for (const auto& [id, old] : previous.stretched)
    if (!pass.frame.rig_stretch.contains(id) && old != 1) mark(id);
  // Landmark depth offsets (their XY is part of `mapped`).
  const auto& depths = ObjectConstraintMappings::depths(sampled);
  result.depths.assign(depths.begin(), depths.end());
  std::unordered_map<Uuid, double> depth_before(previous.depths.begin(), previous.depths.end());
  for (const auto& [id, dz] : result.depths)
    if (const auto old = depth_before.find(id); old == depth_before.end() || old->second != dz) mark(id);
  for (const auto& [id, old] : previous.depths)
    if (!depths.contains(id)) mark(id);
  return std::move(result);
}

const ConstraintTagState* constraint_tag_state(std::span<const ConstraintTagState> tags, const Uuid& tag) noexcept {
  const auto found = std::ranges::find(tags, tag, &ConstraintTagState::tag);
  return found == tags.end() ? nullptr : &*found;
}

const RigChainResult* rig_chain_state(std::span<const RigChainResult> chains, const Uuid& tag) noexcept {
  const auto found = std::ranges::find(chains, tag, &RigChainResult::tag);
  return found == chains.end() ? nullptr : &*found;
}
}  // namespace vecto::core
