#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "path_animation_edit.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }
ActionResult success() { return {true, {}}; }

bool replace_resized_path(Document& candidate, const Document& displayed,
    PathIntent path, bool auto_key, std::int32_t frame,
    std::int32_t playback_start, AnimationInterpolation interpolation) {
  const auto id = path.id;
  const auto transform = path.transform;
  const auto* source = displayed.find_path(id);
  if (!source || !replace_animated_path(candidate, displayed, std::move(path),
          auto_key, frame, playback_start, interpolation)) return false;
  auto resized = *candidate.find_path(id);
  std::vector<AnimationSample> keys;
  const auto compensate = [&](double& base, double shown, double requested,
                              std::string_view property) {
    if (requested == shown) return;
    const auto* track = candidate.find_container_animation_track(id, property);
    if (track ? track->enabled : auto_key)
      keys.push_back({{}, id, std::string(property), requested});
    else base = requested;
  };
  compensate(resized.transform.origin.x, source->transform.origin.x,
      transform.origin.x, kTransformOriginX);
  compensate(resized.transform.origin.y, source->transform.origin.y,
      transform.origin.y, kTransformOriginY);
  compensate(resized.transform.position.x, source->transform.position.x,
      transform.position.x, kTransformPositionX);
  compensate(resized.transform.position.y, source->transform.position.y,
      transform.position.y, kTransformPositionY);
  if (!candidate.replace_path(id, std::move(resized))) return false;
  for (const auto& key : keys)
    if (!animation_component_editable(candidate, {id, key.property}) ||
        !candidate.upsert_animation_key(id, key.property, frame, key.value, interpolation))
      return false;
  return true;
}
} // namespace

ActionResult PathCommands::stream_resize_path(Point factors, Point local_anchor) {
  if (!editor_.session_.transaction || editor_.session_.transaction->captured_targets.size() != 1)
    return failure("Shape resize requires one captured Curve");
  if (!std::isfinite(factors.x) || !std::isfinite(factors.y) ||
      !std::isfinite(local_anchor.x) || !std::isfinite(local_anchor.y) ||
      factors.x <= 0.0 || factors.y <= 0.0)
    return failure("Shape resize factors must be finite and positive");
  const auto id = editor_.session_.transaction->captured_targets.front();
  const auto& before = editor_.session_.transaction->before.document;
  auto& sampled_cache = editor_.session_.transaction->sampled_before;
  if (!sampled_cache || sampled_cache->first != editor_.timeline_.current_frame)
    sampled_cache.emplace(editor_.timeline_.current_frame,
        sampled_document_at_frame(before, editor_.timeline_.current_frame, before.mutation_revision(), {}));
  const Document& displayed = sampled_cache->second;
  const auto* source = displayed.find_path(id);
  if (!source || editor_.session_.document.effective_lock(id, LockScope::transform))
    return failure("Curve is unavailable or locked");
  auto path = *source;
  for (auto& contour : path.contours) {
    for (auto& anchor : contour.anchors) {
      if (factors.x != 1.0)
        anchor.position.x = local_anchor.x + (anchor.position.x - local_anchor.x) * factors.x;
      if (factors.y != 1.0)
        anchor.position.y = local_anchor.y + (anchor.position.y - local_anchor.y) * factors.y;
      for (auto* handle : {&anchor.incoming, &anchor.outgoing}) {
        if (*handle) {
          (*handle)->x *= factors.x;
          (*handle)->y *= factors.y;
        }
      }
    }
  }
  // Move the pivot through the same local-space resize as the anchors.
  // Compensate its parent-space position so the object matrix (and therefore
  // the resized geometry and any children) does not move a second time.
  const auto matrix = affine_from(source->transform);
  const Point pivot_delta{
      (source->transform.origin.x - local_anchor.x) * (factors.x - 1.0),
      (source->transform.origin.y - local_anchor.y) * (factors.y - 1.0)};
  path.transform.origin.x += pivot_delta.x;
  path.transform.origin.y += pivot_delta.y;
  path.transform.position.x += matrix.a * pivot_delta.x + matrix.c * pivot_delta.y;
  path.transform.position.y += matrix.b * pivot_delta.x + matrix.d * pivot_delta.y;
  // Every preview is an absolute resize of the press-time sampled pose. Starting
  // from intent also removes keys from earlier previews when the pointer returns
  // to its starting position, without baking any sampled companion channels.
  Document candidate = before;
  if (!replace_resized_path(candidate, displayed, std::move(path), editor_.timeline_.auto_key,
          editor_.timeline_.current_frame, editor_.timeline.active_timeline().playback_start, editor_.timeline_.default_interpolation))
    return failure("Curve shape resize failed");
  publish_component_edit(editor_.session_.document, std::move(candidate), {id});
  editor_.session_.transaction->position_feedback_excluded = true;
  editor_.evaluate();
  return success();
}

ActionResult PathCommands::restore_path_shape() {
  if (editor_.session_.transaction || editor_.session_.selection.ordered.size() != 1)
    return failure("Restore Shape requires one idle Curve selection");
  const auto id = editor_.session_.selection.ordered.front();
  const auto* base = editor_.session_.document.find_path(id);
  const auto* shown = editor_.session.evaluated_document().find_path(id);
  if (!base || !shown || editor_.session_.document.effective_lock(id, LockScope::transform))
    return failure("Curve is unavailable or locked");
  auto path = *shown;
  if (path.contours.size() != base->contours.size() ||
      !std::ranges::equal(path.contours, base->contours, {}, [](const auto& contour) {
        return contour.anchors.size();
      }, [](const auto& contour) { return contour.anchors.size(); }))
    return failure("Curve topology differs from its authored shape");
  for (std::size_t c = 0; c < path.contours.size(); ++c)
    for (std::size_t a = 0; a < path.contours[c].anchors.size(); ++a) {
      auto& anchor = path.contours[c].anchors[a];
      const auto& authored = base->contours[c].anchors[a];
      anchor.position = authored.position;
      anchor.incoming = authored.incoming;
      anchor.outgoing = authored.outgoing;
    }
  path.transform.origin = base->transform.origin;
  path.transform.position = base->transform.position;
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  if (!replace_resized_path(candidate, editor_.session.evaluated_document(), std::move(path), editor_.timeline_.auto_key,
          editor_.timeline_.current_frame, editor_.timeline.active_timeline().playback_start, editor_.timeline_.default_interpolation))
    return failure("Restore Curve shape failed");
  publish_component_edit(editor_.session_.document, std::move(candidate), {id});
  editor_.evaluate();
  editor_.push_history("Restore Curve Shape", before);
  return success();
}

}  // namespace vecto::core
