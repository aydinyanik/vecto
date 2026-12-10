#include "vecto/core/motion_tracking_chunks.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace vecto::core {
namespace {
double seconds_of(const TrackingFrameTable& table, std::int64_t pts) noexcept {
  return (double(pts) - double(table.origin_pts)) * table.time_base_num / table.time_base_den;
}
} // namespace
const TrackingSegment* TrackingFrameTable::segment(std::uint32_t id) const noexcept {
  for (const auto& value : segments) if (value->id == id) return value.get();
  return nullptr;
}
std::optional<TrackingFrameRef> TrackingFrameTable::at_time(double seconds) const noexcept {
  // The decoder's rule: the last frame starting at or before t (tolerance 1e-7), if t < its end.
  const auto t = seconds + 1e-7;
  const auto segment = std::upper_bound(segments.begin(), segments.end(), t,
      [&](double time, const auto& value) { return time < seconds_of(*this, value->frames.front().pts); });
  if (segment == segments.begin()) return std::nullopt;
  const auto& value = **std::prev(segment);
  const auto frame = std::upper_bound(value.frames.begin(), value.frames.end(), t,
      [&](double time, const auto& span) { return time < seconds_of(*this, span.pts); });
  const auto& span = *std::prev(frame);
  if (!(seconds < seconds_of(*this, span.end_pts))) return std::nullopt;
  return TrackingFrameRef{value.id, value.first + static_cast<std::int32_t>(std::prev(frame) - value.frames.begin())};
}
std::optional<TrackingFrameRef> TrackingFrameTable::locate(const SourceFrameId& frame) const noexcept {
  if (!compatible(frame)) return std::nullopt;
  const auto segment = std::ranges::upper_bound(segments, frame.pts, {}, [](const auto& value) { return value->frames.front().pts; });
  if (segment == segments.begin()) return std::nullopt;
  const auto& value = **std::prev(segment);
  const auto at = std::ranges::lower_bound(value.frames, frame.pts, {}, &TrackingFrameSpan::pts);
  if (at == value.frames.end() || at->pts != frame.pts) return std::nullopt;
  return TrackingFrameRef{value.id, value.first + static_cast<std::int32_t>(at - value.frames.begin())};
}
SourceFrameId TrackingFrameTable::frame(const TrackingSegment& value, std::int32_t offset) const noexcept {
  const auto& span = value.frames[static_cast<std::size_t>(offset - value.first)];
  return SourceFrameId{span.pts, span.end_pts, time_base_num, time_base_den, stream, origin_pts};
}
std::optional<SourceFrameId> TrackingFrameTable::frame(TrackingFrameRef ref) const noexcept {
  const auto* value = segment(ref.segment);
  if (!value || ref.offset < value->first || ref.offset >= value->end()) return std::nullopt;
  return frame(*value, ref.offset);
}
bool TrackingFrameTable::compatible(const SourceFrameId& frame) const noexcept {
  return frame.stream == stream && frame.time_base_num == time_base_num && frame.time_base_den == time_base_den &&
      frame.origin_pts == origin_pts;
}
std::size_t TrackingFrameTable::size() const noexcept {
  std::size_t count{};
  for (const auto& value : segments) count += value->frames.size();
  return count;
}
bool operator==(const TrackingFrameTable& a, const TrackingFrameTable& b) {
  return a.stream == b.stream && a.time_base_num == b.time_base_num && a.time_base_den == b.time_base_den &&
      a.origin_pts == b.origin_pts && a.next_segment == b.next_segment &&
      std::ranges::equal(a.segments, b.segments, [](const auto& x, const auto& y) { return x == y || *x == *y; });
}
bool same_tracking_frames(const std::shared_ptr<const TrackingFrameTable>& a,
    const std::shared_ptr<const TrackingFrameTable>& b) noexcept {
  return a == b || (a && b && *a == *b);
}
std::shared_ptr<const TrackingFrameTable> merge_tracking_frames(const std::shared_ptr<const TrackingFrameTable>& base,
    const SourceFrameId& identity, std::vector<SourceFrameId> frames) {
  TrackingFrameTable table;
  if (base) {
    if (!base->compatible(identity)) throw std::runtime_error("Tracking source stream or time base changed");
    table.stream = base->stream; table.time_base_num = base->time_base_num; table.time_base_den = base->time_base_den;
    table.origin_pts = base->origin_pts; table.segments = base->segments; table.next_segment = base->next_segment;
  } else {
    table.stream = identity.stream; table.time_base_num = identity.time_base_num; table.time_base_den = identity.time_base_den;
    table.origin_pts = identity.origin_pts;
  }
  std::ranges::sort(frames, {}, &SourceFrameId::pts);
  for (std::size_t i = 0; i < frames.size(); ++i)
    if (!table.compatible(frames[i]) || frames[i].end_pts <= frames[i].pts || (i && frames[i - 1].end_pts > frames[i].pts))
      throw std::runtime_error("Decoded source frames are not consecutive in one stream");
  bool changed{};
  std::size_t i{};
  while (i < frames.size()) {
    if (const auto ref = table.locate(frames[i])) {
      if (table.frame(*ref)->end_pts != frames[i].end_pts) throw std::runtime_error("Decoded source frame intervals changed");
      ++i; continue;
    }
    // A maximal group of new frames, consecutive in this run.
    std::size_t j = i;
    while (j < frames.size() && !table.locate(frames[j])) ++j;
    const auto next = std::ranges::upper_bound(table.segments, frames[i].pts, {}, [](const auto& value) { return value->frames.front().pts; });
    const auto position = next - table.segments.begin();
    // New frames never fall inside an existing run of consecutive decoded frames.
    if (next != table.segments.begin() && (*std::prev(next))->frames.back().end_pts > frames[i].pts)
      throw std::runtime_error("Decoded source frames disagree with the tracker's frame table");
    if (next != table.segments.end() && frames[j - 1].end_pts > (*next)->frames.front().pts)
      throw std::runtime_error("Decoded source frames disagree with the tracker's frame table");
    std::vector<TrackingFrameSpan> spans;
    spans.reserve(j - i);
    for (auto k = i; k < j; ++k) spans.push_back({frames[k].pts, frames[k].end_pts});
    // Continuing an edge keeps that segment's offsets; the frame before/after the group in
    // this run is the decoded neighbour, so the extended segment stays consecutive.
    const bool after_previous = i > 0 && next != table.segments.begin() && (*std::prev(next))->frames.back().pts == frames[i - 1].pts;
    const bool before_next = j < frames.size() && next != table.segments.end() && (*next)->frames.front().pts == frames[j].pts;
    if (after_previous) {
      auto value = std::make_shared<TrackingSegment>(**std::prev(next));
      value->frames.insert(value->frames.end(), spans.begin(), spans.end());
      table.segments[static_cast<std::size_t>(position - 1)] = std::move(value);
    } else if (before_next) {
      if (std::int64_t((*next)->first) - std::int64_t(spans.size()) < std::numeric_limits<std::int32_t>::min() / 2)
        throw std::runtime_error("Tracking frame table offset range exhausted");
      auto value = std::make_shared<TrackingSegment>(**next);
      value->frames.insert(value->frames.begin(), spans.begin(), spans.end());
      value->first -= static_cast<std::int32_t>(spans.size());
      table.segments[static_cast<std::size_t>(position)] = std::move(value);
    } else {
      auto value = std::make_shared<TrackingSegment>();
      value->id = table.next_segment++; value->frames = std::move(spans);
      table.segments.insert(table.segments.begin() + position, std::move(value));
    }
    changed = true; i = j;
  }
  if (!changed && base) return base;
  return finish_tracking_frames(std::move(table));
}
std::vector<TrackObservation> tracking_observations(const TrackingFrameTable& table, const TrackSamples& samples,
    std::vector<TrackCorners>* corners) {
  std::vector<TrackObservation> result;
  result.reserve(samples.summary.samples);
  const bool surface = !samples.runs.empty() && !samples.runs.front().corners.empty();
  if (corners) { corners->clear(); if (surface) corners->reserve(samples.summary.samples); }
  for (const auto& run : samples.runs) {
    const auto* segment = table.segment(run.segment);
    if (!segment) throw std::runtime_error("Tracking samples reference a missing frame segment");
    for (std::size_t i = 0; i < run.samples.size(); ++i) {
      const auto& s = run.samples[i];
      result.push_back({table.frame(*segment, run.first + static_cast<std::int32_t>(i)), s.position(), s.quality(), s.error(), s.valid(),
          s.backward(), s.excluded()});
      if (corners && surface) corners->push_back(i < run.corners.size() ? tracking_corners(s.position(), run.corners[i]) : TrackCorners{});
    }
  }
  return result;
}
namespace {
// Lost samples enclosed by valid samples of the same run: a loss tracking recovered from.
std::uint32_t run_gaps(const TrackRun& run) noexcept {
  const auto first = std::ranges::find_if(run.samples, &TrackSample::valid);
  if (first == run.samples.end()) return 0;
  const auto last = std::ranges::find_if(run.samples.rbegin(), run.samples.rend(), &TrackSample::valid);
  return static_cast<std::uint32_t>(std::count_if(first, last.base(), [](const TrackSample& s) { return !s.valid() && !s.excluded(); }));
}
std::uint32_t run_excluded(const TrackRun& run) noexcept {
  return static_cast<std::uint32_t>(std::ranges::count_if(run.samples, &TrackSample::excluded));
}
} // namespace
TrackSummary tracking_summary(const TrackingFrameTable& table, const std::vector<TrackRun>& runs) {
  TrackSummary summary;
  double error{};
  bool any{};
  for (const auto& run : runs) {
    summary.samples += static_cast<std::uint32_t>(run.samples.size());
    const auto* segment = table.segment(run.segment);
    summary.gaps += run_gaps(run); summary.excluded += run_excluded(run);
    for (std::size_t i = 0; i < run.samples.size(); ++i) {
      const auto& sample = run.samples[i];
      if (!sample.valid()) continue;
      const auto pts = segment ? segment->frames[static_cast<std::size_t>(run.first - segment->first) + i].pts : run.begin_pts;
      if (!any) summary.first_valid = pts;
      any = true; summary.last_valid = pts; ++summary.valid; error += sample.error();
    }
  }
  if (summary.valid) summary.mean_error = static_cast<float>(error / summary.valid);
  return summary;
}
TrackCornerOffsets tracking_corner_offsets(Point position, const std::array<Point, 4>& corners) noexcept {
  TrackCornerOffsets result{};
  for (std::size_t i = 0; i < 4; ++i) {
    result[2 * i] = static_cast<float>(corners[i].x - position.x); result[2 * i + 1] = static_cast<float>(corners[i].y - position.y);
  }
  return result;
}
std::array<Point, 4> tracking_corners(Point position, const TrackCornerOffsets& offsets) noexcept {
  std::array<Point, 4> result{};
  for (std::size_t i = 0; i < 4; ++i) result[i] = {position.x + double(offsets[2 * i]), position.y + double(offsets[2 * i + 1])};
  return result;
}
TrackSamples pack_tracking_samples(const TrackingFrameTable& table, std::span<const TrackObservation> observations,
    std::span<const TrackCorners> corners) {
  if (!corners.empty() && corners.size() != observations.size()) throw std::runtime_error("Surface sample corners are incomplete");
  TrackSamples result;
  const TrackingSegment* segment{};
  std::int64_t previous = std::numeric_limits<std::int64_t>::min();
  bool any_valid{};
  double error{};
  for (std::size_t index = 0; index < observations.size(); ++index) {
    const auto& o = observations[index];
    if (!std::isfinite(o.position.x) || !std::isfinite(o.position.y) || !std::isfinite(o.quality) || o.quality < 0 ||
        o.quality > 1 || !std::isfinite(o.error) || o.error < 0 || o.frame.pts <= previous)
      throw std::runtime_error("Invalid tracking sample order or position");
    if (!corners.empty() && !std::ranges::all_of(corners[index], [&](Point p) {
          return std::isfinite(p.x) && std::isfinite(p.y) && std::abs(p.x - o.position.x) < 1e7 && std::abs(p.y - o.position.y) < 1e7; }))
      throw std::runtime_error("Invalid surface sample corners");
    previous = o.frame.pts;
    const auto ref = table.locate(o.frame);
    if (!ref) throw std::runtime_error("Tracking sample frame is missing from the frame table");
    auto* run = result.runs.empty() ? nullptr : &result.runs.back();
    if (!run || run->segment != ref->segment || run->first + static_cast<std::int32_t>(run->samples.size()) != ref->offset) {
      segment = table.segment(ref->segment);
      result.runs.push_back({ref->segment, ref->offset, o.frame.pts, o.frame.end_pts, {}});
      run = &result.runs.back();
    }
    const auto& span = segment->frames[static_cast<std::size_t>(ref->offset - segment->first)];
    if (span.end_pts != o.frame.end_pts) throw std::runtime_error("Tracking sample frame interval differs from the frame table");
    run->end_pts = span.end_pts;
    run->samples.push_back(TrackSample::make(o.position, o.quality, o.error, o.valid && !o.excluded, o.backward, o.excluded));
    if (!corners.empty()) run->corners.push_back(tracking_corner_offsets(o.position, corners[index]));
    auto& summary = result.summary;
    ++summary.samples;
    if (o.valid && !o.excluded) {
      if (!any_valid) summary.first_valid = o.frame.pts;
      any_valid = true; summary.last_valid = o.frame.pts; ++summary.valid; error += o.error;
    }
  }
  if (result.summary.valid) result.summary.mean_error = static_cast<float>(error / result.summary.valid);
  for (auto& run : result.runs) {
    run.samples.shrink_to_fit(); run.corners.shrink_to_fit(); result.summary.gaps += run_gaps(run); result.summary.excluded += run_excluded(run);
  }
  result.runs.shrink_to_fit();
  return result;
}
const TrackSample* tracking_sample_at(const TrackSamples& samples, TrackingFrameRef ref) noexcept {
  for (const auto& run : samples.runs)
    if (run.segment == ref.segment && ref.offset >= run.first && ref.offset - run.first < static_cast<std::int32_t>(run.samples.size()))
      return &run.samples[static_cast<std::size_t>(ref.offset - run.first)];
  return nullptr;
}
std::optional<std::size_t> tracking_run_at(const TrackSamples& samples, TrackingFrameRef ref, std::int64_t pts) noexcept {
  const auto after = std::ranges::upper_bound(samples.runs, pts, {}, &TrackRun::begin_pts);
  if (after == samples.runs.begin()) return std::nullopt;
  const auto& run = *std::prev(after);
  if (run.segment != ref.segment || ref.offset < run.first || ref.offset - run.first >= static_cast<std::int32_t>(run.samples.size()))
    return std::nullopt;
  return static_cast<std::size_t>(std::prev(after) - samples.runs.begin());
}
std::optional<std::array<Point, 4>> tracking_corners_at(const TrackSamples& samples, TrackingFrameRef ref, std::int64_t pts) noexcept {
  const auto run = tracking_run_at(samples, ref, pts);
  if (!run || samples.runs[*run].corners.empty()) return std::nullopt;
  const auto& value = samples.runs[*run];
  const auto at = static_cast<std::size_t>(ref.offset - value.first);
  return tracking_corners(value.samples[at].position(), value.corners[at]);
}
const TrackSample* tracking_sample_at(const TrackSamples& samples, TrackingFrameRef ref, std::int64_t pts) noexcept {
  const auto run = tracking_run_at(samples, ref, pts);
  return run ? &samples.runs[*run].samples[static_cast<std::size_t>(ref.offset - samples.runs[*run].first)] : nullptr;
}
std::optional<TrackMarkerSample> tracking_marker_at(const TrackSamples& samples,
    const std::optional<TrackingFrameRef>& ref, std::int64_t pts) noexcept {
  if (ref) if (const auto* sample = tracking_sample_at(samples, *ref)) return TrackMarkerSample{sample, *ref, false};
  const TrackRun* before{};
  for (const auto& run : samples.runs) { if (run.begin_pts <= pts) before = &run; else break; }
  if (!before) {
    // Before a backward run's terminal loss: that loss is held as well.
    if (samples.runs.empty() || samples.runs.front().samples.front().valid() || samples.runs.front().samples.front().excluded()) return std::nullopt;
    const auto& run = samples.runs.front();
    return TrackMarkerSample{&run.samples.front(), {run.segment, run.first}, true};
  }
  if (before->samples.back().valid() || before->samples.back().excluded()) return std::nullopt;
  return TrackMarkerSample{&before->samples.back(), {before->segment, before->first + static_cast<std::int32_t>(before->samples.size()) - 1}, true};
}
std::size_t tracking_samples_bytes(const TrackSamples& samples) noexcept {
  std::size_t bytes = sizeof(samples) + samples.runs.capacity() * sizeof(TrackRun) + samples.encoded.capacity() + samples.diagnostic.capacity();
  for (const auto& run : samples.runs) bytes += run.samples.capacity() * sizeof(TrackSample) + run.corners.capacity() * sizeof(TrackCornerOffsets);
  return bytes;
}
std::size_t tracking_frames_bytes(const TrackingFrameTable& table) noexcept {
  std::size_t bytes = sizeof(table) + table.segments.capacity() * sizeof(table.segments.front()) + table.encoded.capacity();
  for (const auto& value : table.segments) bytes += sizeof(TrackingSegment) + value->frames.capacity() * sizeof(TrackingFrameSpan);
  return bytes;
}
} // namespace vecto::core
