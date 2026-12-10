#include "vecto/core/tracking_enabled.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/video_retime_draw.hpp"
#include "vecto/core/video_time_map.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace vecto::core {
namespace {
constexpr double kTolerance = 1e-6;
constexpr AnimationSamplingRules kStep{true, false};
std::optional<bool> sampled(const AnimationTrack& track, double frame) {
  const auto value = sample_track(track, frame, kStep);
  const auto* flag = value ? std::get_if<bool>(&*value) : nullptr;
  return flag ? std::optional{*flag} : std::nullopt;
}
} // namespace
bool tracking_frame_excluded(const TrackingEnabledTimes& enabled, const SourceFrameId& frame) noexcept {
  const auto& times = enabled.times;
  if (times.empty()) return false;
  const auto begin = frame.seconds() - kTolerance, end = frame.end_seconds() - kTolerance;
  const auto first = std::ranges::lower_bound(times, begin, {}, &std::pair<double, bool>::first);
  bool shown{};
  for (auto at = first; at != times.end() && at->first < end; ++at) {
    if (!at->second) return true;
    shown = true;
  }
  if (shown) return false;
  // No timeline frame shows it (a retime or a rounded time base skipped it): it is off when the
  // shown frame on either side is off, so an off span never leaves an unseen frame valid at its edge.
  return (first != times.end() && !first->second) || (first != times.begin() && !std::prev(first)->second);
}
bool tracking_excluded(const PointTrackIntent& point, const TrackingEnabledTimes* keyed, const SourceFrameId& frame) noexcept {
  return keyed ? tracking_frame_excluded(*keyed, frame) : !point.enabled;
}
const TrackingEnabledTimes* TrackingExclusion::times(Uuid track) const noexcept {
  if (keyed.empty()) return nullptr;
  const auto at = keyed.find(track);
  return at == keyed.end() ? nullptr : at->second.get();
}
bool TrackingExclusion::same(const TrackingExclusion& other) const noexcept {
  if (keyed.size() != other.keyed.size()) return false;
  for (const auto& [id, times] : keyed) {
    const auto at = other.keyed.find(id);
    if (at == other.keyed.end() || !(*at->second == *times)) return false;
  }
  return true;
}
TrackingExclusion tracking_exclusion(const Document& document, const ImageIntent& footage, Uuid tracker, double fps,
    const VideoCadence* cadence, std::stop_token stop) {
  TrackingExclusion result;
  const auto animated = tracking_enabled_animation(document, tracker);
  if (animated.empty() || !footage.video || !(fps > 0)) return result;
  // Every timeline frame of the clip's span, mapped to the source time it shows (the display rule).
  const auto table = VideoTimeTable::compile(document, footage);
  const auto first = static_cast<std::int64_t>(std::floor(table->start() * fps));
  const auto last = static_cast<std::int64_t>(std::ceil(table->end() * fps));
  if (last - first > 1000000) throw std::runtime_error("The footage's timeline span exceeds the Enabled sampling budget");
  std::vector<std::pair<double, std::int64_t>> shown;
  shown.reserve(static_cast<std::size_t>(std::max<std::int64_t>(last - first + 1, 0)));
  for (auto f = first; f <= last && !stop.stop_requested(); ++f)
    if (const auto source = table->source(double(f) / fps)) {
      const auto mapped = video_cadence_correspondence(*source, footage.video->retime.remove_duplicates, cadence);
      shown.emplace_back(mapped.pending ? *source : mapped.source, f);
    }
  std::ranges::stable_sort(shown, {}, &std::pair<double, std::int64_t>::first);
  // Base values from one walk over the records (a lookup per track would scan them).
  std::unordered_map<Uuid, bool> base;
  if (const auto* intent = document.motion_tracking.find(tracker))
    for (const auto& point : intent->points) if (animated.contains(point.id)) base.emplace(point.id, point.enabled);
  for (const auto& [id, track] : animated) {
    auto times = std::make_shared<TrackingEnabledTimes>();
    times->times.reserve(shown.size());
    const auto at = base.find(id);
    const bool fallback = at == base.end() || at->second;
    for (const auto& [source, frame] : shown) times->times.emplace_back(source, sampled(*track, double(frame)).value_or(fallback));
    result.keyed.emplace(id, std::move(times));
  }
  return result;
}
TrackingEnabledAnimation tracking_enabled_animation(const Document& document, Uuid tracker) {
  TrackingEnabledAnimation animated;
  const auto visit = [&](const AnimationTrack& track) {
    if (track.owner != tracker || !track.enabled || track.keys.empty() || !track.property.starts_with(kTrackingTrackPrefix)) return;
    if (const auto channel = tracking_channel_of_address(track.property); channel && channel->second == TrackingChannel::enabled)
      animated.emplace(channel->first, &track);
  };
  const auto& tracks = document.raw_only_animation_tracks();
  if (const auto positions = document.animation_track_positions(tracker)) { for (const auto at : *positions) visit(tracks[at]); }
  else for (const auto& track : tracks) visit(track);
  return animated;
}
bool tracking_enabled_at(const TrackingEnabledAnimation& animated, const PointTrackIntent& point, double frame) {
  const auto at = animated.find(point.id);
  if (at == animated.end()) return point.enabled;
  return sampled(*at->second, frame).value_or(point.enabled);
}
TrackingTrackFacts tracking_track_facts(const MotionTrackerIntent& tracker, const PointTrackIntent& point, const TrackingEnabledTimes* keyed,
    const TrackingAnalysisInputs* inputs) {
  TrackingTrackFacts facts;
  if (!point.samples || !tracker.frames) return facts;
  const auto& stored = point.samples->summary;
  const bool older = tracking_may_be_older(point, inputs);
  // Without Enabled keys the base value holds on every frame: no per-frame work unless a key
  // was set after a run.
  if (!keyed && !point.enabled) { facts.summary.samples = facts.summary.excluded = stored.samples; return facts; }
  if (!keyed && !older) { facts.summary = stored; return facts; }
  const auto& table = *tracker.frames;
  auto& summary = facts.summary;
  double error{};
  for (const auto& run : point.samples->runs) {
    const auto* segment = table.segment(run.segment);
    if (!segment) continue;
    summary.samples += static_cast<std::uint32_t>(run.samples.size());
    std::uint32_t pending{}; // lost samples since the last valid one of this run
    bool seen{};
    for (std::size_t i = 0; i < run.samples.size(); ++i) {
      const auto& sample = run.samples[i];
      const auto frame = table.frame(*segment, run.first + static_cast<std::int32_t>(i));
      if (sample.excluded() || (keyed && tracking_frame_excluded(*keyed, frame))) { ++summary.excluded; continue; }
      if (!sample.valid()) { ++pending; continue; }
      if (seen) summary.gaps += pending;
      pending = 0; seen = true;
      if (!summary.valid) summary.first_valid = frame.pts;
      summary.last_valid = frame.pts; ++summary.valid; error += sample.error();
      if (!older) continue;
      const auto reason = tracking_older_reason(point, TrackObservation{frame, sample.position(), sample.quality(), sample.error(), true,
          sample.backward()}, keyed, inputs);
      facts.older += reason != TrackingOlder::none;
      facts.older_masks += reason == TrackingOlder::masks;
      facts.older_lens += reason == TrackingOlder::lens;
    }
  }
  if (summary.valid) summary.mean_error = static_cast<float>(error / summary.valid);
  return facts;
}
} // namespace vecto::core
