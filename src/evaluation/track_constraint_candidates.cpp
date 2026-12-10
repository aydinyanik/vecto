#include "vecto/core/track_constraint.hpp"

#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/object_constraint_pass.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core {
namespace {
constexpr double kDegrees = 180.0 / std::numbers::pi;

AffineTransform turned(double degrees, double factor) noexcept {
  const double r = degrees / kDegrees;
  return {std::cos(r) * factor, std::sin(r) * factor, -std::sin(r) * factor, std::cos(r) * factor, 0, 0};
}
AffineTransform linear(AffineTransform m) noexcept {
  m.tx = m.ty = 0;
  return m;
}
}  // namespace

std::vector<TrackCandidate> track_constraint_candidates(
    TrackConstraintLookup& lookup, const ConstraintTag& tag, const std::vector<const ConstraintTarget*>& resolved,
    const ConstraintPose& from, bool local, const AffineTransform& parent, const TrackWorld& world,
    ConstraintTagState& state, std::string& problem) {
  std::vector<TrackCandidate> candidates;
  const auto mask = constraint_written_channels(tag);
  const bool turns = mask.rotation, scales = mask.scale_x || mask.scale_y;
  const auto fit = turns || scales ? lookup.fit(tag) : std::nullopt;
  const auto parent_inverse = inverse(parent);
  if (local && !parent_inverse) {
    problem = "The parent transform is singular";
    return candidates;
  }
  std::string first_problem, lost_note;
  std::size_t lost{};
  for (const auto* target : resolved) {
    const auto shown = std::ranges::find(state.targets, target->id, &ConstraintTargetState::target);
    if (shown == state.targets.end()) continue;
    shown->valid = false;
    const auto sampled = lookup.sample(*target, tag.settings.hold, nullptr, tag.settings.solved_point);
    if (!sampled.problem.empty()) {
      shown->note = sampled.problem;
      if (first_problem.empty()) first_problem = sampled.problem;
      continue;
    }
    shown->note = sampled.note;
    if (!sampled.valid) {
      // One reason for the whole tag when every lost target shares it (e.g. pending footage timing).
      lost_note = !lost || lost_note == sampled.note ? sampled.note : std::string{};
      ++lost;
      continue;
    }
    const auto tracker = target->object;
    const auto footage_world = world(lookup.footage(tracker));
    const auto raw = lookup.to_local(tracker, sampled.source);
    if (!footage_world || !raw) { ++lost; continue; }
    // A perspective-stabilized footage (tracking_plate_warp.hpp): the attach point sits on the
    // displayed plate, and its frame turns and scales with the plate's warp there.
    const auto& plate = lookup.plate_warp(tracker);
    if (!plate.problem.empty()) {
      shown->note = plate.problem;
      if (first_problem.empty()) first_problem = plate.problem;
      continue;
    }
    const auto at = plate.to_displayed(*raw);
    const auto warp = plate.jacobian(*raw);
    if (!at || !warp) { ++lost; continue; }
    // The attach frame in the tag's space: its origin the attach point; its axes the footage's
    // linear placement after the fit (footage-local), linear(space) ∘ turned(fit), so mirrored
    // (det < 0) and non-uniformly scaled footage turn and stretch offsets exactly as the image
    // moves. Each part applies only where the tag writes it: Rotation alone keeps the footage's
    // shape at unit area (no scale), Scale alone is the uniform factor (no turn).
    const auto space = local ? compose(*parent_inverse, *footage_world) : *footage_world;
    const auto footage_linear = compose(linear(space), AffineTransform{(*warp)[0], (*warp)[1], (*warp)[2], (*warp)[3], 0, 0});
    const double footage_scale =
        std::sqrt(std::abs(footage_linear.a * footage_linear.d - footage_linear.b * footage_linear.c));
    const double fit_scale = scales && fit ? fit->scale : 1.0;
    AffineTransform axes{};
    if (turns && footage_scale > 1e-12)
      axes = compose(footage_linear, turned(fit ? fit->rotation : 0.0, scales ? fit_scale : 1.0 / footage_scale));
    else if (scales)
      axes = turned(0.0, fit_scale * footage_scale);
    const double angle = std::atan2(axes.b, axes.a) * kDegrees;
    const double factor = std::sqrt(std::abs(axes.a * axes.d - axes.b * axes.c));
    const auto origin = transform_point(space, *at);
    ConstraintPose pose = from;
    const auto offset = transform_point(axes, target->offset_position);
    pose.position = {origin.x + offset.x, origin.y + offset.y};
    // Without a fit, Rotation and Scale keep the incoming pose (fewer than two valid tracks).
    if (fit) {
      if (turns) pose.rotation = angle + target->offset_rotation;
      if (mask.scale_x) pose.scale.x = factor * target->offset_scale.x;
      if (mask.scale_y) pose.scale.y = factor * target->offset_scale.y;
    }
    candidates.push_back({pose, target->weight});
    // Published in artboard space (Set Offset, offset drags and the link line read it).
    const auto world_axes = local ? compose(linear(parent), axes) : axes;
    shown->valid = true;
    shown->pivot = shown->frame_position = transform_point(*footage_world, *at);
    shown->framed = true;
    shown->frame_rotation = shown->frame_angle = std::atan2(world_axes.b, world_axes.a) * kDegrees;
    shown->frame_stretch = world_axes;
  }
  if (candidates.empty()) {
    if (!first_problem.empty() && !lost) problem = first_problem;
    else if (state.note.empty())
      state.note = !lost_note.empty() && lost_note != "Lost on this frame" ? lost_note
                   : resolved.size() > 1 ? "The tracks are lost on this frame" : "The track is lost on this frame";
    return candidates;
  }
  if ((turns || scales) && !fit)
    state.note = "Rotation and Scale follow two or more valid tracks with different reference points";
  else if (fit && fit->frozen)
    state.note = "Rotation and Scale hold the nearest two-track fit";
  return candidates;
}
}  // namespace vecto::core
