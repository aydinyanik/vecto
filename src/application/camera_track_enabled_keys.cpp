// Enabled keys on a track's observations (TRACK-003 T3a-2 Clean Up, TRACK-004 T4c repair; spec 11.5).
#include "camera_track_enabled_keys.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/video_retime_draw.hpp"
#include "vecto/core/video_time_map.hpp"
#include <algorithm>
#include <cmath>
#include <map>

namespace vecto::core {
std::optional<ShownFrames> shown_frames(const Document& document, const ImageIntent& image, const MotionTrackerIntent& tracker, double fps) {
  if (!tracker.frames || !image.video || fps <= 0) return std::nullopt;
  const auto table = VideoTimeTable::compile(document, image);
  const auto cadence = image.video_source ? image.video_source->cadence(false) : nullptr;
  const auto first = static_cast<std::int64_t>(std::floor(table->start() * fps));
  const auto last = static_cast<std::int64_t>(std::ceil(table->end() * fps));
  if (last < first || last - first > 1000000) return std::nullopt;
  ShownFrames shown; shown.first = std::int32_t(first); shown.last = std::int32_t(last);
  for (auto f = first; f <= last; ++f) {
    const auto source = table->source(double(f) / fps);
    if (!source) continue;
    const auto mapped = video_cadence_correspondence(*source, image.video->retime.remove_duplicates, cadence.get());
    const auto index = tracker.frames->at_time(mapped.pending ? *source : mapped.source);
    const auto frame = index ? tracker.frames->frame(*index) : std::nullopt;
    if (!frame) continue;
    auto [at, inserted] = shown.by_pts.try_emplace(frame->pts, std::int32_t(f), std::int32_t(f));
    if (!inserted) { at->second.first = std::min(at->second.first, std::int32_t(f)); at->second.second = std::max(at->second.second, std::int32_t(f)); }
  }
  return shown;
}

EnabledKeying key_enabled_off(Document& candidate, const Document& document, Uuid tracker_id, const PointTrackIntent& point,
                              std::span<const std::int64_t> pts, const ShownFrames& shown, const TrackingEnabledAnimation& animated) {
  const auto address = tracking_enabled_address(point.id);
  const auto* track = document.find_base_animation_track(tracker_id, address);
  // Keys on a disabled Enabled animation would change nothing: such tracks are skipped (the caller names them).
  if (track && !track->enabled) return EnabledKeying::disabled;
  // The timeline frames to turn off, as maximal runs.
  std::vector<std::int32_t> off;
  for (const auto p : pts)
    if (const auto at = shown.by_pts.find(p); at != shown.by_pts.end())
      for (auto f = at->second.first; f <= at->second.second; ++f) off.push_back(f);
  std::ranges::sort(off);
  off.erase(std::unique(off.begin(), off.end()), off.end());
  if (off.empty()) return EnabledKeying::nothing;
  const auto keyed = [&](double frame) { return track && std::ranges::any_of(track->keys, [&](const AnimationKey& k) { return k.frame == frame; }); };
  const auto keyed_before = [&](double frame) { return track && std::ranges::any_of(track->keys, [&](const AnimationKey& k) { return k.frame <= frame; }); };
  std::map<std::int32_t, bool> keys;
  for (std::size_t i = 0; i < off.size();) {
    std::size_t j = i;
    while (j + 1 < off.size() && off[j + 1] == off[j] + 1) ++j;
    const auto a = off[i], b = off[j];
    // Off over the run; the value shown before and after it stays (Step keys hold until the next).
    if (a > shown.first && !keyed_before(a - 1) && !keys.contains(a - 1)) keys[a - 1] = tracking_enabled_at(animated, point, a - 1);
    for (auto f = a; f <= b; ++f) if (f == a || keyed(f)) keys[f] = false;
    if (b < shown.last && !keyed(b + 1)) keys.try_emplace(b + 1, tracking_enabled_at(animated, point, b + 1));
    i = j + 1;
  }
  AnimationTrack source;
  source.owner = tracker_id; source.property = address; source.value_type = AnimationValueType::boolean;
  for (const auto& [frame, value] : keys) {
    auto& key = source.keys.emplace_back();
    key.id = make_uuid_v7(); key.frame = frame; key.value.emplace<bool>(value); key.interpolation = AnimationInterpolation::step;
  }
  return candidate.paste_animation_track(source, {tracker_id, address}, 0.) ? EnabledKeying::keyed : EnabledKeying::failed;
}
} // namespace vecto::core
