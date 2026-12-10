#pragma once
// API-028 (docs/slices/API-028-tracking.md): ID resolution and the explicit-frame source plate shared by the tracking
// describe, edits and runs.
#include "vecto/core/automation_tracking.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/video_retime_draw.hpp"

#include <algorithm>
#include <span>
#include <string_view>
#include <unordered_map>

namespace vecto::core::tracking_support {
inline LifecycleRefusal refuse(std::string code, std::string message) { return {std::move(code), std::move(message)}; }

inline std::unordered_map<std::string_view, Uuid> node_index(const Document& document) {
  std::unordered_map<std::string_view, Uuid> nodes;  // untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  return nodes;
}
// A node by its ID text (`not_found` when absent).
inline std::optional<Uuid> node(const Document& document, const std::string& text) {
  for (const auto& id : document.visible_order())
    if (id.text() == text) return id;
  return std::nullopt;
}
// The tracker an ID names: a Motion Tracker, or (with `footage`) video footage meaning its tracker.
inline const MotionTrackerIntent* tracker_of(const Document& document, const Uuid& id, bool footage) {
  if (const auto* tracker = document.motion_tracking.find(id)) return tracker;
  return footage ? document.motion_tracking.for_footage(id) : nullptr;
}
// Track IDs of `tracker` (`not_found`, `duplicate`).
inline std::vector<Uuid> tracks_of(const MotionTrackerIntent& tracker, std::span<const std::string> names,
                                   std::vector<PropertyTargetRefusal>& refused) {
  std::vector<Uuid> ids;
  for (const auto& name : names) {
    const PointTrackIntent* found{};
    for (const auto& point : tracker.points)
      if (point.id.text() == name) { found = &point; break; }
    if (!found) refused.push_back({name, {}, "not_found"});
    else if (std::ranges::find(ids, found->id) != ids.end()) refused.push_back({name, {}, "duplicate"});
    else ids.push_back(found->id);
  }
  return ids;
}
// The playback range a run must stay inside (the desktop's transport rule).
inline std::pair<std::int32_t, std::int32_t> playback_range(EditorCore& editor) {
  const auto timeline = editor.timeline.preview_playback() ? editor.timeline.preview_timeline() : editor.timeline.active_timeline();
  return {timeline.playback_start, timeline.playback_end};
}
struct Plate final {
  std::optional<SourcePlate> plate;
  std::optional<LifecycleRefusal> refusal;
};
// The source frame the footage shows at timeline `frame`: an exact decode on the calling (editor) thread, as the
// canvas would display it, without waiting for a published frame.
inline Plate plate_at(EditorCore& editor, const ImageIntent& image, std::int32_t frame) {
  if (!image.video) return {std::nullopt, refuse("not_eligible", "The footage is not a video")};
  if (!image.video_source) return {std::nullopt, refuse("not_ready", "The footage is still loading")};
  const auto cadence = image.video_source->cadence(false);
  const auto sample = video_frame_correspondence(editor.session_.document, image,
                                                 frame / editor.timeline.active_timeline().fps, cadence.get());
  if (!sample.active) return {std::nullopt, refuse("not_displayed", "The footage is not shown at that frame")};
  bool exact{};
  const auto pixels = image.video_source->frame(sample.source, true, &exact);
  if (!pixels || !pixels->source_frame) return {std::nullopt, refuse("not_ready", "The footage frame could not be decoded")};
  return {SourcePlate{*pixels->source_frame, tracking_image_domain(*pixels)}, std::nullopt};
}
}  // namespace vecto::core::tracking_support
