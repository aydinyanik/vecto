#include "constraint_offsets.hpp"
#include "tracking_links.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/rig_binding.hpp"
#include "../evaluation/object_constraint_kinds.hpp"
#include "../evaluation/rig_pose_layer.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

namespace vecto::core {
namespace {
// The parent space of a node (its parent's world, else its artboard's).
std::optional<AffineTransform> parent_world(const Document& document, const Uuid& id) {
  if (const auto parent = document.parent_of(id)) return document.world_matrix(*parent);
  const auto* board = document.owning_artboard(id);
  if (!board) return std::nullopt;
  return affine_from(board->transform);
}
Point pivot_of(const Document& document, const Uuid& id) {
  const auto* transform = document.transform_of(id);
  return transform ? transform->origin : Point{};
}
bool within(const Document& document, const Uuid& node, const Uuid& ancestor) {
  for (std::optional<Uuid> at = node; at; at = document.parent_of(*at))
    if (*at == ancestor) return true;
  return false;
}
const ConstraintTargetState* frame_of(const ConstraintTagState* state, const Uuid& target) {
  if (!state) return nullptr;
  const auto found = std::ranges::find(state->targets, target, &ConstraintTargetState::target);
  return found == state->targets.end() || !found->framed ? nullptr : &*found;
}
}  // namespace

std::optional<ConstraintTarget> held_offset(const Document& shown, const Uuid& owner, const AffineTransform& pose,
                                            const ConstraintTag& tag, const ConstraintTarget& target,
                                            const ConstraintTagState* state) {
  const auto target_world = target.object.empty() ? std::nullopt : shown.world_matrix(target.object);
  if (!target_world) return std::nullopt;
  auto result = target;
  switch (tag.kind) {
    case ObjectConstraintKind::parent: {
      const auto target_inverse = inverse(*target_world);
      if (!target_inverse) return std::nullopt;
      set_parent_offset(result, compose(*target_inverse, pose));
      return result;
    }
    case ObjectConstraintKind::aim:
    case ObjectConstraintKind::path_follow:
    case ObjectConstraintKind::attach: {
      // Measured in the target's frame: the aimed or tangent rotation, and for curves
      // the position along and across the tangent.
      const auto* frame = frame_of(state, target.id);
      if (!frame) return std::nullopt;
      const auto mine = constraint_pose(pose, pivot_of(shown, owner));
      result.offset_rotation = std::remainder(mine.rotation - frame->frame_rotation, 360.0);
      if (tag.kind == ObjectConstraintKind::aim) return result;
      const Point d{mine.position.x - frame->frame_position.x, mine.position.y - frame->frame_position.y};
      const double angle = frame->frame_angle * std::numbers::pi / 180.0, c = std::cos(angle), s = std::sin(angle);
      const auto turned = [&](Point p, double sign) { return Point{c * p.x - sign * s * p.y, sign * s * p.x + c * p.y}; };
      // Follow Stretch: offsets are measured before the artwork's stretch, and the scale
      // offset undoes the stretch along the owner's axes so it keeps its size.
      const bool stretch = tag.kind == ObjectConstraintKind::attach && tag.settings.follow_stretch;
      const auto& m = frame->frame_stretch;
      const double det = m.a * m.d - m.b * m.c;
      const auto unstretched = [&](Point p) {
        return stretch && std::abs(det) > 1e-12 ? Point{(m.d * p.x - m.c * p.y) / det, (-m.b * p.x + m.a * p.y) / det} : p;
      };
      if (stretch) {
        const double a = (mine.rotation - frame->frame_angle) * std::numbers::pi / 180.0;
        const double sx = std::hypot(m.a * std::cos(a) + m.c * std::sin(a), m.b * std::cos(a) + m.d * std::sin(a));
        const double sy = std::hypot(-m.a * std::sin(a) + m.c * std::cos(a), -m.b * std::sin(a) + m.d * std::cos(a));
        result.offset_scale = {sx > 1e-12 ? 1 / sx : 1.0, sy > 1e-12 ? 1 / sy : 1.0};
      }
      if (!tag.settings.align) {
        result.offset_position = stretch ? turned(unstretched(turned(d, -1)), 1) : d;
        result.offset_rotation = target.offset_rotation;
        return result;
      }
      result.offset_position = unstretched(turned(d, -1));
      return result;
    }
    case ObjectConstraintKind::track: return track_held_offset(shown, owner, pose, tag, target, state);
    case ObjectConstraintKind::transform: break;
    default: return std::nullopt;  // Limit, Distance, Spring and Delay have no target offsets
  }
  const bool local = tag.space == ObjectConstraintSpace::local;
  const auto owner_parent = parent_world(shown, owner), target_parent = parent_world(shown, target.object);
  const auto owner_inverse = owner_parent ? inverse(*owner_parent) : std::nullopt;
  const auto target_inverse = target_parent ? inverse(*target_parent) : std::nullopt;
  if (local && (!owner_inverse || !target_inverse)) return std::nullopt;
  const auto mine = constraint_pose(local ? compose(*owner_inverse, pose) : pose, pivot_of(shown, owner));
  const auto theirs = constraint_pose(local ? compose(*target_inverse, *target_world) : *target_world,
                                      pivot_of(shown, target.object));
  result.offset_position = {mine.position.x - theirs.position.x, mine.position.y - theirs.position.y};
  result.offset_rotation = std::remainder(mine.rotation - theirs.rotation, 360.0);
  result.offset_scale = {std::abs(theirs.scale.x) > 1e-12 ? mine.scale.x / theirs.scale.x : 1.0,
                         std::abs(theirs.scale.y) > 1e-12 ? mine.scale.y / theirs.scale.y : 1.0};
  return result;
}

std::optional<ConstraintPin> attach_pin(const EditorCore& editor, const Uuid& owner, const AffineTransform& pose,
                                        const Uuid& target) {
  const auto& shown = editor.session.evaluated_document();
  const auto pivot = transform_point(pose, pivot_of(shown, owner));
  const auto bound = [&](const DrawItem& item) {
    return within(shown, item.owner, target) && !rig_bindings_over(shown, item.owner).empty();
  };
  // The topmost bound part under the pivot, else the nearest point of a bound outline.
  const DrawItem* chosen = nullptr;
  Point at = pivot;
  for (const auto* item : editor.frame.hit_order(pivot))
    if (bound(*item) && hit_test_draw_item(*item, pivot)) { chosen = item; break; }
  double best = std::numeric_limits<double>::infinity();
  if (!chosen)
    for (const auto& item : editor.frame.scene().items.view()) {
      if (!bound(item)) continue;
      std::optional<Point> near;
      if (item.path) {
        const auto table = geometry::build_arc_length_table(*transform_canonical_path(item.path, item.world_matrix),
                                                            EvaluationQuality::final);
        if (const auto frame = nearest_frame(table, pivot)) near = frame->point;
      } else if (const auto back = inverse(item.world_matrix)) {
        const auto local = transform_point(*back, pivot);
        const auto& box = item.local_bounds;
        near = transform_point(item.world_matrix, {std::clamp(local.x, box.x, box.x + box.width),
                                                   std::clamp(local.y, box.y, box.y + box.height)});
      }
      if (!near) continue;
      if (const double distance = std::hypot(near->x - pivot.x, near->y - pivot.y); distance < best) {
        best = distance;
        chosen = &item;
        at = *near;
      }
    }
  if (!chosen) return std::nullopt;
  const auto rest = rig_binding_rest_point(shown, chosen->owner, at);
  const auto part_world = shown.world_matrix(chosen->owner);
  const auto back = part_world ? inverse(*part_world) : std::nullopt;
  if (!rest || !back) return std::nullopt;
  return ConstraintPin{chosen->owner, transform_point(*back, *rest)};
}

std::optional<ConstraintTagState> preview_constraint_tag(const EditorCore& editor, const Uuid& owner,
                                                         const std::vector<ConstraintTag>& tags, const Uuid& tag) {
  auto shown = editor.session.evaluated_document();
  if (!shown.object_constraints.set(owner, tags)) return std::nullopt;
  EvalContext fields;
  fields.authored = &editor.session_.document;
  fields.sampled = &shown;
  fields.frame = editor.timeline_.current_frame;
  std::vector<Uuid> changed;
  const ConstraintStrengthOverride zero{tag, 0.0};
  auto solved = solve_object_constraints(shown, fields, {}, changed,
                                         {.overrides = std::span{&zero, 1}, .owners = std::span{&owner, 1}});
  const auto* state = constraint_tag_state(solved, tag);
  return state ? std::optional{*state} : std::nullopt;
}

std::optional<double> held_distance(const Document& shown, const Uuid& owner, const AffineTransform& pose,
                                    const ConstraintTag& tag, const ConstraintTagState& state) {
  Point center{};
  double total{};
  for (const auto& target : tag.targets) {
    const auto found = std::ranges::find(state.targets, target.id, &ConstraintTargetState::target);
    if (found == state.targets.end() || !found->valid || target.weight <= 0) continue;
    center.x += found->pivot.x * target.weight;
    center.y += found->pivot.y * target.weight;
    total += target.weight;
  }
  if (total <= 0) return std::nullopt;
  const auto pivot = transform_point(pose, pivot_of(shown, owner));
  return std::hypot(pivot.x - center.x / total, pivot.y - center.y / total);
}
void offset_edits(std::vector<PropertyEdit>& edits, const Uuid& tag, const ConstraintTarget& held) {
  edits.push_back({constraint_target_address(tag, held.id, kConstraintOffsetX), held.offset_position.x});
  edits.push_back({constraint_target_address(tag, held.id, kConstraintOffsetY), held.offset_position.y});
  edits.push_back({constraint_target_address(tag, held.id, kConstraintOffsetRotation), held.offset_rotation});
  edits.push_back({constraint_target_address(tag, held.id, kConstraintOffsetScaleX), held.offset_scale.x});
  edits.push_back({constraint_target_address(tag, held.id, kConstraintOffsetScaleY), held.offset_scale.y});
}

void hold_pose(const EditorCore& editor, const Uuid& owner, std::vector<ConstraintTag>& tags, ConstraintTag& tag,
               ConstraintTarget& target) {
  if (target.object.empty() || tag.kind == ObjectConstraintKind::path_follow || tag.kind == ObjectConstraintKind::stabilize) return;
  if (tag.kind == ObjectConstraintKind::track) return track_hold_pose(editor, owner, tags, tag);
  const auto* published = constraint_tag_state(editor.frame.constraint_tags(), tag.id);
  const auto& shown = editor.session.displayed_document();
  const auto hold = published ? std::optional{published->applied ? published->solved : published->incoming}
                              : shown.world_matrix(owner);
  if (!hold) return;
  // Attach on bound artwork pins where the owner is now.
  if (tag.kind == ObjectConstraintKind::attach)
    target.pin = target.selection.empty() ? attach_pin(editor, owner, *hold, target.object) : std::nullopt;
  if (tag.kind == ObjectConstraintKind::transform || tag.kind == ObjectConstraintKind::parent) {
    if (const auto held = held_offset(shown, owner, *hold, tag, target, nullptr)) target = *held;
    return;
  }
  const auto preview = preview_constraint_tag(editor, owner, tags, tag.id);
  if (!preview) return;
  if (tag.kind == ObjectConstraintKind::distance) {
    // The first target keeps the current distance.
    if (std::ranges::count_if(tag.targets, [](const auto& entry) { return !entry.object.empty(); }) == 1)
      if (const auto distance = held_distance(shown, owner, *hold, tag, *preview)) {
        tag.settings.distance = *distance;
        tag.settings.distance_max = std::max(tag.settings.distance_max, *distance);
      }
    return;
  }
  if (const auto held = held_offset(shown, owner, *hold, tag, target, &*preview)) target = *held;
}

void retarget(const EditorCore& editor, const Uuid& owner, std::vector<ConstraintTag>& tags, ConstraintTag& tag,
              ConstraintTarget& target, const Uuid& object) {
  if (target.object != object) {
    target.selection = {};
    target.pin.reset();
    target.track.reset();
  }
  target.object = object;
  hold_pose(editor, owner, tags, tag, target);
}
namespace {
using PoseChannels = std::array<double, 5>;  // position x, y, rotation, scale x, y

double largest(const PoseChannels& value) {
  double result{};
  for (const double entry : value) result = std::max(result, std::abs(entry));
  return result;
}
// Solves `jacobian` · step = `residual` (columns per channel) by partial pivoting;
// empty when a channel has no effect on the residual.
std::optional<PoseChannels> newton_step(const std::array<PoseChannels, 5>& jacobian, const PoseChannels& residual) {
  std::array<std::array<double, 6>, 5> rows{};
  for (std::size_t row = 0; row < 5; ++row) {
    for (std::size_t column = 0; column < 5; ++column) rows[row][column] = jacobian[column][row];
    rows[row][5] = residual[row];
  }
  for (std::size_t pivot = 0; pivot < 5; ++pivot) {
    std::size_t chosen = pivot;
    for (std::size_t row = pivot + 1; row < 5; ++row)
      if (std::abs(rows[row][pivot]) > std::abs(rows[chosen][pivot])) chosen = row;
    if (std::abs(rows[chosen][pivot]) < 1e-12) return std::nullopt;
    std::swap(rows[pivot], rows[chosen]);
    for (std::size_t row = pivot + 1; row < 5; ++row) {
      const double factor = rows[row][pivot] / rows[pivot][pivot];
      for (std::size_t column = pivot; column < 6; ++column) rows[row][column] -= factor * rows[pivot][column];
    }
  }
  PoseChannels step{};
  for (std::size_t row = 5; row-- > 0;) {
    double value = rows[row][5];
    for (std::size_t column = row + 1; column < 5; ++column) value -= rows[row][column] * step[column];
    step[row] = value / rows[row][row];
  }
  return step;
}
}  // namespace

std::optional<TransformIntent> direct_transform(const EditorCore& editor, const Uuid& owner,
                                                const std::vector<Uuid>& switched) {
  const auto& shown = editor.session.displayed_document();
  const auto* transform = shown.transform_of(owner);
  if (!transform) return std::nullopt;
  const ConstraintTagState* first{};
  const ConstraintTagState* last{};
  std::vector<ConstraintStrengthOverride> off;
  bool unswitched{}, interleaved{};
  for (const auto& state : editor.frame.constraint_tags()) {
    if (state.owner != owner) continue;
    if (std::ranges::find(switched, state.tag) == switched.end()) {
      // Poses tags blend before the pass (rig_pose_layer) and solve nothing in it: their
      // pose is part of every tag's incoming world, which the shortcut already holds.
      const auto* tag = shown.object_constraints.tag(state.tag);
      unswitched = unswitched || !tag || tag->kind != ObjectConstraintKind::poses;
      continue;
    }
    if (!first) first = &state;
    last = &state;
    interleaved = interleaved || unswitched;
    off.push_back({state.tag, 0.0});
  }
  if (!first) return std::nullopt;
  // T' = T ∘ (world before the first switched tag)⁻¹ ∘ (world after the last one): exact
  // when no other tag of the owner solves before the last switched one.
  // Copies: reading the evaluated document below may adopt a newer frame.
  const auto incoming = inverse(first->incoming);
  const auto held = last->solved;
  const auto last_tag = last->tag;
  const auto origin = transform->origin;
  const double rotation = transform->rotation;
  auto local = incoming ? decompose(compose(compose(affine_from(*transform), *incoming), held), origin) : std::nullopt;
  const auto unwrapped = [&](std::optional<TransformIntent> value) {
    if (value) value->rotation = rotation + std::remainder(value->rotation - rotation, 360.0);
    return value;
  };
  const auto target = decompose(held, origin);
  if (!local || !interleaved || !target) return unwrapped(local);
  // Other tags see the changed own transform: solve the owner's stack with the switched
  // tags off until the world after the last one is `held` again (Newton steps on the five
  // channels), so tags after it keep their incoming pose.
  // The evaluated document holds animation input: node-graph writes and Poses blends are
  // restored or moved into the rig mapping, which the pass clears. Each solve reapplies
  // them over the trial own transform, as normal evaluation does before the pass.
  const auto input = editor.session.evaluated_document();
  if (!input.transform_of(owner)) return unwrapped(local);
  const auto graph_writes = editor.evaluation_.frame().graph_evaluation.writes;
  const auto revision = input.mutation_revision() + 1;
  const auto residual = [&](const PoseChannels& at) -> std::optional<PoseChannels> {
    auto candidate = input;
    auto* edited = candidate.mutable_transform(owner);
    if (!edited) return std::nullopt;
    edited->position = {at[0], at[1]};
    edited->rotation = at[2];
    edited->scale = {at[3], at[4]};
    edited->affine.reset();
    apply_graph_writes(candidate, graph_writes, revision, {});
    (void)apply_rig_poses(candidate, revision);
    EvalContext fields;
    fields.authored = &editor.session_.document;
    fields.sampled = &candidate;
    fields.frame = editor.timeline_.current_frame;
    std::vector<Uuid> changed;
    const auto solved = solve_object_constraints(candidate, fields, {}, changed,
                                                 {.overrides = off, .owners = std::span{&owner, 1}});
    const auto* state = constraint_tag_state(solved, last_tag);
    const auto world = state ? decompose(state->solved, origin) : std::nullopt;
    if (!world) return std::nullopt;
    return PoseChannels{target->position.x - world->position.x, target->position.y - world->position.y,
                        std::remainder(target->rotation - world->rotation, 360.0),
                        target->scale.x - world->scale.x, target->scale.y - world->scale.y};
  };
  PoseChannels at{local->position.x, local->position.y, local->rotation, local->scale.x, local->scale.y};
  auto error = residual(at);
  auto best = at;
  double best_error = error ? largest(*error) : std::numeric_limits<double>::infinity();
  for (int iteration = 0; error && largest(*error) > 1e-9 && iteration < 8; ++iteration) {
    std::array<PoseChannels, 5> jacobian{};
    bool measured = true;
    for (std::size_t channel = 0; channel < 5 && measured; ++channel) {
      auto probe = at;
      const double delta = 1e-6 * std::max(1.0, std::abs(at[channel]));
      probe[channel] += delta;
      const auto moved = residual(probe);
      measured = moved.has_value();
      if (measured)
        for (std::size_t row = 0; row < 5; ++row) jacobian[channel][row] = ((*moved)[row] - (*error)[row]) / delta;
    }
    const auto step = measured ? newton_step(jacobian, *error) : std::nullopt;
    if (!step) break;  // another tag fully overrides a channel: keep the closest pose found
    for (std::size_t channel = 0; channel < 5; ++channel) at[channel] -= (*step)[channel];
    error = residual(at);
    if (error && largest(*error) < best_error) {
      best = at;
      best_error = largest(*error);
    }
  }
  local->position = {best[0], best[1]};
  local->rotation = best[2];
  local->scale = {best[3], best[4]};
  local->affine.reset();
  return unwrapped(local);
}
}  // namespace vecto::core
