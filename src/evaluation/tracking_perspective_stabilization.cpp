#include "vecto/core/tracking_perspective_stabilization.hpp"

#include "stabilize_math.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/motion_tracking_chunks.hpp"
#include "vecto/core/object_constraint_settings.hpp"
#include "vecto/core/projective_transform.hpp"
#include "vecto/core/temporal_track_sample.hpp"
#include "vecto/core/track_constraint.hpp"
#include "vecto/core/tracking_enabled.hpp"
#include "vecto/core/tracking_stabilization.hpp"
#include "vecto/core/tracking_surface.hpp"
#include "vecto/core/video_intent.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace vecto::core {
namespace {
constexpr double kAutoScaleMax = 10;
constexpr std::size_t kMemoEntries = 16;
constexpr std::size_t kMemoBytes = std::size_t{32} << 20;
constexpr std::size_t kScalesPerSeries = 8;
std::atomic<std::uint64_t> series_builds{0};

using Frame = detail::SmoothFrame<8>;  // the four corners (x, y), footage local
struct Series final {
  struct Segment final {
    std::uint32_t id{};
    std::int32_t first{};
    std::size_t base{}, size{};
  };
  std::vector<Segment> segments;
  std::vector<Frame> frames;
  [[nodiscard]] std::size_t bytes() const noexcept { return sizeof(Series) + segments.size() * sizeof(Segment) + frames.size() * sizeof(Frame); }
  [[nodiscard]] const Segment* segment(std::uint32_t id) const noexcept {
    const auto found = std::ranges::find(segments, id, &Segment::id);
    return found == segments.end() ? nullptr : &*found;
  }
  [[nodiscard]] const Frame* at(TrackingFrameRef ref) const noexcept {
    const auto* s = segment(ref.segment);
    if (!s || ref.offset < s->first || ref.offset >= s->first + std::int32_t(s->size)) return nullptr;
    return &frames[s->base + std::size_t(ref.offset - s->first)];
  }
};
template <class T>
bool same_owner(const std::weak_ptr<T>& a, const std::shared_ptr<T>& b) noexcept {
  return !a.owner_before(b) && !b.owner_before(a);
}
// Owner identities of the inputs (weak: a freed input is never mistaken for a new one) and the values
// the series reads.
struct Key final {
  std::weak_ptr<const TrackingFrameTable> table;
  std::weak_ptr<const TrackingExclusion> exclusion;
  std::weak_ptr<const TrackSamples> samples;
  const TrackingEnabledTimes* keyed{};
  bool enabled{};
  std::vector<TrackingAnchor> anchors;
  Point source_size{}, object_size{};
};
struct Scale final {
  std::array<double, 6> settings{};  // reference segment/offset, smooth, radius, source range
  double factor{1};
  bool limited{};
};
struct Memo final {
  Key key;
  std::shared_ptr<const Series> series;
  std::vector<Scale> scales;  // most recent first
};
std::mutex& memo_mutex() { static std::mutex mutex; return mutex; }
std::vector<Memo>& memos() { static std::vector<Memo> entries; return entries; }

bool matches(const Key& key, const std::shared_ptr<const TrackingFrameTable>& table, const std::shared_ptr<const TrackingExclusion>& exclusion,
             const PointTrackIntent& point, const TrackingEnabledTimes* keyed, Point source_size, Point object_size) {
  return key.source_size == source_size && key.object_size == object_size && key.keyed == keyed && key.enabled == point.enabled &&
         same_owner(key.table, table) && same_owner(key.exclusion, exclusion) && same_owner(key.samples, point.samples) &&
         key.anchors == point.anchors;
}
// Least recently used first out, at most kMemoEntries entries and kMemoBytes (the newest is kept).
void trim(std::vector<Memo>& entries) {
  std::size_t bytes{};
  for (std::size_t i = 0; i < entries.size(); ++i) {
    bytes += entries[i].series->bytes();
    if ((i > 0 && bytes > kMemoBytes) || i + 1 > kMemoEntries) { entries.resize(i); return; }
  }
}

// A surface's corners on one table frame under the shared sample rule (track_point_at): its
// stored sample, else a key on that frame; none when lost, excluded or untracked.
std::optional<SurfaceQuad> corners_at(const TrackingFrameTable& table, const PointTrackIntent& point, TrackingFrameRef ref,
                                      const TrackingEnabledTimes* keyed) {
  if (!track_point_at(table, point, ref, keyed)) return std::nullopt;
  const auto* segment = table.segment(ref.segment);
  const auto frame = table.frame(*segment, ref.offset);
  if (point.samples)
    if (const auto stored = tracking_corners_at(*point.samples, ref, frame.pts)) return *stored;
  for (const auto& anchor : point.anchors)
    if (anchor.frame == frame) return anchor.corners;
  return std::nullopt;
}

std::shared_ptr<const Series> build_series(const TrackingFrameTable& table, const PointTrackIntent& point, const TrackingEnabledTimes* keyed,
                                           Point source_size, Point object_size) {
  series_builds.fetch_add(1, std::memory_order_relaxed);
  auto series = std::make_shared<Series>();
  for (const auto& segment : table.segments) {
    series->segments.push_back({segment->id, segment->first, series->frames.size(), segment->frames.size()});
    series->frames.resize(series->frames.size() + segment->frames.size());
  }
  for (const auto& segment : series->segments) {
    for (std::size_t j = 0; j < segment.size; ++j) {
      auto& frame = series->frames[segment.base + j];
      const auto quad = corners_at(table, point, {segment.id, segment.first + std::int32_t(j)}, keyed);
      if (!quad) continue;
      for (std::size_t c = 0; c < 4; ++c) {
        const auto local = tracking_source_to_local((*quad)[c], source_size, object_size);
        frame.raw[2 * c] = local.x;
        frame.raw[2 * c + 1] = local.y;
      }
      frame.valid = true;
    }
    detail::smooth_runs<8>(std::span(series->frames).subspan(segment.base, segment.size), segment.first);
  }
  return series;
}

SurfaceQuad quad_of(const std::array<double, 8>& values) noexcept {
  return {{{values[0], values[1]}, {values[2], values[3]}, {values[4], values[5]}, {values[6], values[7]}}};
}
// The homography taking quad `from` onto quad `to` (both from the unit square).
std::optional<ProjectiveTransform> quad_to_quad(const SurfaceQuad& from, const SurfaceQuad& to) noexcept {
  const auto a = surface_homography(from), b = surface_homography(to);
  const auto inverse = a ? a->inverted() : std::nullopt;
  if (!inverse || !b) return std::nullopt;
  return compose(*b, *inverse);
}
std::optional<std::array<Point, 4>> mapped(const ProjectiveTransform& h, const std::array<Point, 4>& points) noexcept {
  std::array<Point, 4> out{};
  for (std::size_t i = 0; i < 4; ++i) {
    const auto p = h.in_front(points[i]) ? h.map(points[i]) : std::nullopt;
    if (!p) return std::nullopt;
    out[i] = *p;
  }
  return out;
}
}  // namespace

PerspectiveStabilization perspective_stabilization(TrackConstraintLookup& lookup, const Uuid& tracker, const Uuid& surface,
                                                   const PerspectiveStabilizeSettings& settings) {
  PerspectiveStabilization result;
  const auto& doc = lookup.document();
  const auto view = lookup.frame_of(tracker);
  if (!view.problem.empty()) { result.problem = view.problem; return result; }
  const auto* point = view.intent ? view.intent->points.find(surface) : nullptr;
  if (!point) { result.problem = "The surface track was deleted: pick another surface"; return result; }
  if (!point->surface) { result.problem = "\"" + point->name + "\" is a point track: pick a surface track"; return result; }
  if (view.origin && *view.origin != point->seed_frame.origin_pts) {
    result.problem = "The footage's frame numbering changed since tracking: retrack the surface";
    return result;
  }
  result.note = view.note;
  if (!view.usable || !view.image || !view.image->video) return result;
  if (!view.intent->frames) { result.note = "No tracked frames yet"; return result; }
  const auto& frames = view.intent->frames;
  const auto& table = *frames;
  const auto number = std::llround(settings.reference_frame);
  const auto pts = std::isfinite(settings.reference_frame) ? stabilize_frame_pts(doc, tracker, number) : std::nullopt;
  const auto reference = pts ? table.at_time((double(*pts) - double(table.origin_pts)) * table.time_base_num / table.time_base_den)
                             : std::nullopt;
  if (!reference) { result.problem = "The Reference Frame is not tracked: set it on a tracked frame"; return result; }
  const auto radius = std::clamp<std::int64_t>(settings.smoothing, 0, kStabilizeSmoothingMax);
  // The corner series: from the memo, else built once outside the lock.
  const auto* keyed = lookup.enabled_times(tracker, *point);
  const auto exclusion = lookup.exclusion(tracker);
  const auto find_memo = [&](std::vector<Memo>& all) {
    return std::ranges::find_if(all, [&](const Memo& m) {
      return matches(m.key, frames, exclusion, *point, keyed, view.source_size, view.object_size);
    });
  };
  std::shared_ptr<const Series> series;
  {
    const std::lock_guard lock(memo_mutex());
    auto& all = memos();
    if (const auto found = find_memo(all); found != all.end()) {
      std::rotate(all.begin(), found, std::next(found));
      series = all.front().series;
    }
  }
  if (!series) {
    auto made = build_series(table, *point, keyed, view.source_size, view.object_size);
    const std::lock_guard lock(memo_mutex());
    auto& all = memos();
    if (const auto found = find_memo(all); found != all.end()) series = found->series;  // a concurrent lane stored it first
    else {
      Memo value;
      value.key = {frames, exclusion, point->samples, keyed, point->enabled, point->anchors, view.source_size, view.object_size};
      value.series = made;
      all.insert(all.begin(), std::move(value));
      trim(all);
      series = std::move(made);
    }
  }
  const auto* ref_frame = series->at(*reference);
  if (!ref_frame || !ref_frame->valid) { result.problem = "The surface has no sample on the Reference Frame"; return result; }
  const auto& ref_segment = *series->segment(reference->segment);
  const auto smooth_at = [&](const Series::Segment& segment, std::int32_t offset) {
    return detail::smooth_fit<8>([&](std::int32_t at) -> const Frame& {
      return series->frames[segment.base + std::size_t(at - segment.first)];
    }, offset, radius);
  };
  const auto q_ref = quad_of(ref_frame->raw);
  // Smooth: the normalization taking the smoothed path's Reference Frame value onto the surface there.
  std::optional<ProjectiveTransform> normal;
  if (settings.smooth) {
    normal = quad_to_quad(quad_of(smooth_at(ref_segment, reference->offset)), q_ref);
    if (!normal) { result.problem = "The smoothed surface is degenerate on the Reference Frame"; return result; }
  }
  // The plate's rectangle (its source frame's corners) and centre, footage local.
  const auto source = view.source_size;
  const std::array<Point, 4> rect{tracking_source_to_local({0, 0}, source, view.object_size),
                                  tracking_source_to_local({source.x, 0}, source, view.object_size),
                                  tracking_source_to_local({source.x, source.y}, source, view.object_size),
                                  tracking_source_to_local({0, source.y}, source, view.object_size)};
  const Point centre{(rect[0].x + rect[2].x) / 2, (rect[0].y + rect[2].y) / 2};
  // The plate's corners after the correction of a frame with raw corners `raw` and smoothed `smooth`.
  const auto warp = [&](const std::array<double, 8>& raw, const std::array<double, 8>& smooth) -> std::optional<std::array<Point, 4>> {
    std::optional<SurfaceQuad> target = q_ref;
    if (normal) target = mapped(*normal, quad_of(smooth));
    const auto w = target ? quad_to_quad(quad_of(raw), *target) : std::nullopt;
    return w ? mapped(*w, rect) : std::nullopt;
  };
  // Auto Scale over the clip's source range, for these settings.
  if (settings.auto_scale) {
    const auto& video = *view.image->video;
    const double in = video.source_in, out = video_source_out(video);
    const std::array<double, 6> key{double(reference->segment), double(reference->offset), double(settings.smooth), double(radius), in, out};
    const auto find_scale = [&]() -> std::optional<Scale> {
      const std::lock_guard lock(memo_mutex());
      auto& all = memos();
      for (const auto& m : all)
        if (m.series == series)
          if (const auto hit = std::ranges::find(m.scales, key, &Scale::settings); hit != m.scales.end()) return *hit;
      return std::nullopt;
    };
    auto scale = find_scale();
    if (!scale) {
      Scale made{key, 1, false};
      for (const auto& segment : series->segments)
        for (std::size_t j = 0; j < segment.size; ++j) {
          const auto& frame = series->frames[segment.base + j];
          if (!frame.valid) continue;
          const auto at = table.frame(*table.segment(segment.id), segment.first + std::int32_t(j));
          if (at.end_seconds() <= in + 1e-9 || at.seconds() >= out - 1e-9) continue;
          const auto plate = warp(frame.raw, smooth_at(segment, segment.first + std::int32_t(j)));
          const auto z = plate ? detail::cover_scale(*plate, rect, centre) : std::nullopt;
          if (!z || *z > kAutoScaleMax) { made.limited = true; made.factor = kAutoScaleMax; }
          else made.factor = std::max(made.factor, *z);
        }
      scale = made;
      const std::lock_guard lock(memo_mutex());
      for (auto& m : memos())
        if (m.series == series && std::ranges::find(m.scales, key, &Scale::settings) == m.scales.end()) {
          m.scales.insert(m.scales.begin(), made);
          if (m.scales.size() > kScalesPerSeries) m.scales.pop_back();
        }
    }
    result.auto_scale = scale->factor;
    if (scale->limited) result.note = "Auto Scale is limited: the stabilized plate cannot cover its frame";
  }
  const auto zoomed = [&](std::array<Point, 4> plate) {
    for (auto& p : plate) p = {centre.x + (p.x - centre.x) * result.auto_scale, centre.y + (p.y - centre.y) * result.auto_scale};
    return plate;
  };
  // Frames without a correction keep only the Auto Scale zoom (it never pops).
  const auto zoom_only = [&](std::string note) {
    result.note = std::move(note);
    result.corners = zoomed(rect);
    result.valid = true;
    return result;
  };
  // This frame: frame A (toward B across an interpolated retime frame), a shutter tap, or Hold.
  if (!view.a) return zoom_only("Not tracked on this frame");
  const auto* segment = series->segment(view.a->segment);
  if (!segment) return zoom_only("Not tracked on this frame");
  const auto at = [&](std::int32_t offset) -> std::optional<std::array<double, 16>> {
    if (offset < segment->first || offset >= segment->first + std::int32_t(segment->size)) return std::nullopt;
    const auto& frame = series->frames[segment->base + std::size_t(offset - segment->first)];
    if (!frame.valid) return std::nullopt;
    const auto smooth = smooth_at(*segment, offset);
    std::array<double, 16> both{};
    for (std::size_t q = 0; q < 8; ++q) { both[q] = frame.raw[q]; both[8 + q] = smooth[q]; }
    return both;
  };
  auto now = at(view.a->offset);
  if (now && view.b && view.b->segment == view.a->segment && view.fraction > 0)
    if (const auto next = at(view.b->offset))
      for (std::size_t q = 0; q < 16; ++q) (*now)[q] += ((*next)[q] - (*now)[q]) * view.fraction;
  if (now) {
    const double position = view.a->offset + (view.b && view.b->segment == view.a->segment ? view.fraction : 0.0);
    now = temporal_tap<16>(at, view.a->offset, position, view.shutter, *now);
  } else if (settings.hold) {
    // The nearest stabilized frame of this interval (the earlier on a tie).
    for (std::int32_t d = 1; d < std::int32_t(segment->size) && !now; ++d) {
      if ((now = at(view.a->offset - d))) break;
      now = at(view.a->offset + d);
    }
    if (now) { result.held = true; result.note = "Held: lost on this frame"; }
  }
  if (!now) return zoom_only("Lost on this frame");
  std::array<double, 8> raw{}, smooth{};
  for (std::size_t q = 0; q < 8; ++q) { raw[q] = (*now)[q]; smooth[q] = (*now)[8 + q]; }
  const auto plate = warp(raw, smooth);
  if (!plate) return zoom_only("The surface is degenerate on this frame");
  result.corners = zoomed(*plate);
  result.valid = true;
  return result;
}

std::uint64_t perspective_stabilize_series_builds() noexcept { return series_builds.load(std::memory_order_relaxed); }
}  // namespace vecto::core
