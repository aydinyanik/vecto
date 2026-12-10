// 3D Spline point editing in local 3D (docs/features/splines-3d.md). X, Y,
// handles and corner radius follow the Path point policy; local Z uses the same
// policy on its own channels, so a keyed or Auto Key edit never bakes a sampled
// value into the authored base.
#include "vecto/core/animation.hpp"
#include "vecto/core/animation_layers.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/path_point_animation.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/spline_3d.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "path_animation_edit.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vecto::core {
namespace {

ActionResult success(std::string message = {}) {
  return {true, std::move(message)};
}

ActionResult failure(std::string message) {
  return {false, std::move(message)};
}

struct PendingKey final {
  std::string property;
  double frame{};
  double value{};
};

double length(SpatialPoint vector) noexcept {
  return std::sqrt(vector.x * vector.x + vector.y * vector.y + vector.z * vector.z);
}

std::optional<Point> flat_handle(SpatialPoint vector) noexcept {
  if (vector.x == 0.0 && vector.y == 0.0) return std::nullopt;
  return Point{vector.x, vector.y};
}

// The latest key before `frame` on any pose channel of the anchor, as the Path
// policy finds it: a handle that is keyed for the first time keeps its earlier pose.
std::optional<double> earlier_point_key(const Document& document, const Uuid& owner,
                                        const Uuid& anchor, std::int32_t frame) {
  std::optional<double> result;
  const auto prefix = path_point_animation_property(anchor, {});
  for (const auto& track : document.container_animation_tracks()) {
    if (track.owner != owner || !track.enabled || !track.property.starts_with(prefix) ||
        track.property == prefix + "corner_radius")
      continue;
    for (const auto& key : track.keys)
      if (key.frame < frame && (!result || key.frame > *result)) result = key.frame;
  }
  return result;
}

// Stages the spline's edited pose against the displayed one. `edited` holds the
// pose the user sees after the edit; channels that did not change keep their base.
bool replace_animated_spline_3d(Document& document, const Document& displayed, Spline3DIntent edited,
                                bool auto_key, std::int32_t frame, std::int32_t playback_start,
                                AnimationInterpolation interpolation) {
  const Uuid owner = edited.id;
  const Spline3DIntent wanted = edited;
  if (!replace_animated_path(document, displayed, static_cast<const PathIntent&>(edited), auto_key, frame,
                             playback_start, interpolation))
    return false;
  const auto* base = document.splines_3d.find(owner);
  const auto* shown = displayed.splines_3d.find(owner);
  if (!base || !shown) return false;

  Spline3DIntent staged = *base;
  std::vector<PendingKey> keys;
  for (const auto& contour : wanted.contours) {
    for (const auto& anchor : contour.anchors) {
      const auto target = spline_3d_depth(wanted, anchor.id);
      const auto visible = spline_3d_depth(*shown, anchor.id);
      auto next = spline_3d_depth(*base, anchor.id);
      const auto stage = [&](double& base_value, double target_value, double visible_value,
                             std::string_view field) {
        if (target_value == visible_value) return;
        const auto property = path_point_animation_property(anchor.id, field);
        const auto* track = document.find_container_animation_track(owner, property);
        const bool new_handle = !track && field != "position.z";
        const auto earlier = new_handle ? earlier_point_key(document, owner, anchor.id, frame) : std::nullopt;
        if (track ? track->enabled : (auto_key || earlier.has_value())) {
          if (new_handle) {
            const double initial_frame = earlier.value_or(playback_start);
            if (initial_frame < frame) keys.push_back({property, initial_frame, base_value});
          }
          keys.push_back({property, static_cast<double>(frame), target_value});
          return;
        }
        base_value = target_value;
      };
      stage(next.position, target.position, visible.position, "position.z");
      stage(next.incoming, target.incoming, visible.incoming, "incoming.z");
      stage(next.outgoing, target.outgoing, visible.outgoing, "outgoing.z");
      set_spline_3d_depth(staged, next);
    }
  }

  Document candidate = document;
  if (!candidate.splines_3d.replace(std::move(staged))) return false;
  for (const auto& key : keys)
    if (!animation_component_editable(candidate, {owner, key.property}) ||
        !candidate.upsert_animation_key(owner, key.property, key.frame, key.value, interpolation))
      return false;
  publish_component_edit(document, std::move(candidate), {owner});
  return true;
}

}  // namespace

ActionResult PathCommands::stream_spline_3d_points(const std::vector<Spline3DPointMove>& moves) {
  if (!editor_.session_.transaction)
    return failure("3D point drag requires an active transaction");
  if (moves.empty())
    return failure("3D point drag has no targets");
  const Uuid owner = moves.front().target.owner;
  if (!editor_.session_.selection.primary || owner != *editor_.session_.selection.primary)
    return failure("points must belong to the primary 3D Spline");
  for (const auto& move : moves) {
    const auto& position = move.local_position;
    if (move.target.owner != owner || !is_finite(position.x) || !is_finite(position.y) || !is_finite(position.z))
      return failure("3D point positions must be finite and share one owner");
  }
  const auto& displayed = editor_.session.evaluated_document();
  const auto* source = displayed.splines_3d.find(owner);
  if (!source)
    return failure("3D Spline is unavailable");
  if (editor_.session_.document.effective_lock(owner, LockScope::transform))
    return failure("3D Spline is locked");

  Spline3DIntent edited = *source;
  for (const auto& move : moves) {
    const auto contour = std::ranges::find(edited.contours, move.target.contour, &PathContourIntent::id);
    if (contour == edited.contours.end())
      return failure("selected subpath is unavailable");
    const auto found = std::ranges::find(contour->anchors, move.target.anchor, &PathAnchorIntent::id);
    if (found == contour->anchors.end())
      return failure("selected point is unavailable");
    auto& anchor = *found;
    auto depth = spline_3d_depth(edited, anchor.id);
    if (move.target.component == PathComponent::anchor) {
      anchor.position = {move.local_position.x, move.local_position.y};
      depth.position = move.local_position.z;
      set_spline_3d_depth(edited, depth);
      continue;
    }
    const SpatialPoint moved{move.local_position.x - anchor.position.x,
                             move.local_position.y - anchor.position.y,
                             move.local_position.z - depth.position};
    const bool incoming = move.target.component == PathComponent::incoming_handle;
    auto& handle = incoming ? anchor.incoming : anchor.outgoing;
    auto& handle_depth = incoming ? depth.incoming : depth.outgoing;
    auto& opposite = incoming ? anchor.outgoing : anchor.incoming;
    auto& opposite_depth = incoming ? depth.outgoing : depth.incoming;
    // Smooth and symmetric points keep both handles on one line in 3D.
    const bool linked = anchor.type == PathPointType::smooth || anchor.type == PathPointType::symmetric;
    const double moved_length = length(moved);
    if (linked && moved_length > 0.0) {
      const auto other = opposite.value_or(Point{});
      const double opposite_length = anchor.type == PathPointType::symmetric
          ? moved_length
          : length({other.x, other.y, opposite_depth});
      const double scale = -opposite_length / moved_length;
      opposite = flat_handle({moved.x * scale, moved.y * scale, 0.0});
      opposite_depth = moved.z * scale;
    }
    handle = flat_handle(moved);
    handle_depth = moved.z;
    set_spline_3d_depth(edited, depth);
  }

  if (!replace_animated_spline_3d(editor_.session_.document, displayed, std::move(edited),
                                  editor_.timeline_.auto_key, editor_.timeline_.current_frame,
                                  editor_.timeline.active_timeline().playback_start,
                                  editor_.timeline_.default_interpolation)) {
    const auto refusal = selected_layer_base_write_refusal(editor_.session_.document);
    return failure(refusal.empty() ? "3D point drag failed" : refusal);
  }
  editor_.evaluate();
  return success();
}

}  // namespace vecto::core
