#include "vecto/core/tracking_stabilization.hpp"
#include "stabilize_math.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/field_layers.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/temporal_track_sample.hpp"
#include "vecto/core/track_constraint.hpp"
#include "vecto/core/tracking_enabled.hpp"
#include "vecto/core/video_intent.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <memory>
#include <mutex>
#include <numbers>

namespace vecto::core {
namespace {
constexpr double kRadians = std::numbers::pi / 180.0;
constexpr double kAutoScaleMax = 10;  // a plate that cannot cover its frame stops here, with a note
constexpr std::size_t kMemoEntries = 16;
constexpr std::size_t kMemoBytes = std::size_t{32} << 20;
std::atomic<std::uint64_t> series_builds{0};

using Params = std::array<double, 4>;  // translation x, y (footage local), rotation (radians), log scale

// One target as the series reads it.
struct Entry final {
  const ConstraintTarget* target{};
  const PointTrackIntent* point{};
  const TrackingEnabledTimes* keyed{};
};

// The tag's raw motion on every frame of the tracker's table, its smoothing sums and valid runs.
struct Series final {
  struct Segment final {
    std::uint32_t id{};
    std::int32_t first{};
    std::size_t base{}, size{};
  };
  struct Frame final {
    // sum, moment: Σ raw and Σ i·raw over the run's earlier frames (i: offset - run_begin), the
    // prefix sums of the Smooth fit.
    Params raw{}, sum{}, moment{};
    std::int32_t run_begin{}, run_end{};  // the valid run [begin, end) of offsets holding this frame
    bool valid{};
  };
  std::vector<Segment> segments;
  std::vector<Frame> frames;
  Point centroid{};  // the reference constellation's weighted centroid, footage local
  std::size_t reference{};  // series index of the Reference Frame
  std::vector<bool> referenced;  // per entry: it has a sample on the Reference Frame
  [[nodiscard]] std::size_t bytes() const noexcept {
    return sizeof(Series) + segments.size() * sizeof(Segment) + frames.size() * sizeof(Frame) + referenced.size() / 8;
  }
  [[nodiscard]] const Segment* segment(std::uint32_t id) const noexcept {
    const auto found = std::ranges::find(segments, id, &Segment::id);
    return found == segments.end() ? nullptr : &*found;
  }
  [[nodiscard]] std::optional<std::size_t> index(TrackingFrameRef ref) const noexcept {
    const auto* s = segment(ref.segment);
    if (!s || ref.offset < s->first || ref.offset >= s->first + std::int32_t(s->size)) return std::nullopt;
    return s->base + std::size_t(ref.offset - s->first);
  }
};

template <class T>
bool same_owner(const std::weak_ptr<T>& a, const std::shared_ptr<T>& b) noexcept {
  return !a.owner_before(b) && !b.owner_before(a);
}

// Memo key: owner identities of the inputs (weak, so a freed input is never mistaken for a new one)
// and the values the series reads. The Reference Frame is not part of it: an entry keeps the
// series of each Reference Frame it has seen, so an animated Reference Frame builds each keyed
// value once and then never rebuilds while it plays.
struct Key final {
  struct Input final {
    std::weak_ptr<const TrackSamples> samples;
    const TrackingEnabledTimes* keyed{};  // owned by `exclusion`
    bool enabled{};
    double weight{};
    std::vector<TrackingAnchor> anchors;
  };
  std::weak_ptr<const TrackingFrameTable> table;
  std::weak_ptr<const TrackingExclusion> exclusion;
  std::vector<Input> inputs;
  Point source_size{}, object_size{};
};
struct Scale final {
  std::array<double, 6> settings{};  // modes, smoothing, masks, source range
  double factor{1};
  bool limited{};
};
// One Reference Frame's series and its Auto Scale factors (most recent first).
struct Built final {
  TrackingFrameRef reference{};
  bool fit{};
  std::shared_ptr<const Series> series;
  std::vector<Scale> scales;
};
struct Memo final {
  Key key;
  std::vector<Built> built;  // most recent first
};
constexpr std::size_t kReferencesPerEntry = 64;
constexpr std::size_t kScalesPerSeries = 4;
std::mutex& memo_mutex() { static std::mutex mutex; return mutex; }
std::vector<Memo>& memos() { static std::vector<Memo> entries; return entries; }

bool matches(const Key& key, const std::shared_ptr<const TrackingFrameTable>& table,
             const std::shared_ptr<const TrackingExclusion>& exclusion, const std::vector<Entry>& entries,
             Point source_size, Point object_size) {
  if (key.source_size != source_size || key.object_size != object_size || key.inputs.size() != entries.size() ||
      !same_owner(key.table, table) || !same_owner(key.exclusion, exclusion))
    return false;
  for (std::size_t i = 0; i < entries.size(); ++i) {
    const auto& a = key.inputs[i];
    const auto& b = entries[i];
    if (a.keyed != b.keyed || a.enabled != b.point->enabled || a.weight != b.target->weight ||
        !same_owner(a.samples, b.point->samples) || a.anchors != b.point->anchors)
      return false;
  }
  return true;
}
bool same_reference(const Built& built, TrackingFrameRef reference, bool fit) noexcept {
  return built.fit == fit && built.reference == reference;
}
// Bounds the memo (callers hold the mutex): at most kMemoEntries entries, kReferencesPerEntry
// series each and kMemoBytes in all, the least recently used dropped first (the newest is kept).
void trim(std::vector<Memo>& entries) {
  std::size_t bytes{};
  for (std::size_t i = 0; i < entries.size(); ++i) {
    auto& built = entries[i].built;
    if (built.size() > kReferencesPerEntry) built.resize(kReferencesPerEntry);
    for (std::size_t j = 0; j < built.size(); ++j) {
      bytes += built[j].series->bytes();
      if ((i > 0 || j > 0) && bytes > kMemoBytes) {
        built.resize(j);
        entries.resize(built.empty() ? i : i + 1);
        return;
      }
    }
    if (i + 1 >= kMemoEntries) { entries.resize(i + 1); return; }
  }
}

double degrees_to_radians(double degrees) noexcept { return degrees * kRadians; }

// The raw motion of every table frame (spec 7): footage local, about the reference centroid.
std::shared_ptr<const Series> build_series(const TrackingFrameTable& table, const std::vector<Entry>& entries,
                                           TrackingFrameRef reference, bool fit, Point source_size, Point object_size) {
  series_builds.fetch_add(1, std::memory_order_relaxed);
  auto series = std::make_shared<Series>();
  const auto local = [&](Point p) { return tracking_source_to_local(p, source_size, object_size); };
  for (const auto& segment : table.segments) {
    series->segments.push_back({segment->id, segment->first, series->frames.size(), segment->frames.size()});
    series->frames.resize(series->frames.size() + segment->frames.size());
  }
  series->reference = *series->index(reference);
  // The reference constellation: every target with a sample on the Reference Frame.
  std::vector<Point> refs(entries.size());
  series->referenced.assign(entries.size(), false);
  double total{};
  for (std::size_t k = 0; k < entries.size(); ++k)
    if (const auto p = track_point_at(table, *entries[k].point, reference, entries[k].keyed)) {
      refs[k] = local(*p);
      series->referenced[k] = true;
      const double w = entries[k].target->weight;
      total += w;
      series->centroid.x += w * refs[k].x;
      series->centroid.y += w * refs[k].y;
    }
  if (!(total > 0)) return series;
  series->centroid = {series->centroid.x / total, series->centroid.y / total};
  const auto c = series->centroid;
  std::vector<TrackFitPair> pairs;
  std::vector<std::optional<TrackFit>> fits;
  for (const auto& segment : series->segments) {
    fits.assign(segment.size, std::nullopt);
    std::vector<std::uint8_t> sampled(segment.size, 0);
    // Pass 1: translation from the weighted mean displacement; the fit where two targets are valid.
    for (std::size_t j = 0; j < segment.size; ++j) {
      auto& frame = series->frames[segment.base + j];
      const TrackingFrameRef ref{segment.id, segment.first + std::int32_t(j)};
      pairs.clear();
      for (std::size_t k = 0; k < entries.size(); ++k) {
        if (!series->referenced[k]) continue;
        if (const auto p = track_point_at(table, *entries[k].point, ref, entries[k].keyed))
          pairs.push_back({refs[k], local(*p), entries[k].target->weight});
      }
      if (pairs.empty()) continue;
      sampled[j] = 1;
      if (fit) fits[j] = track_similarity(pairs);
      double w{};
      Point cr{}, cq{};
      for (const auto& pair : pairs) {
        w += pair.weight;
        cr.x += pair.weight * pair.reference.x; cr.y += pair.weight * pair.reference.y;
        cq.x += pair.weight * pair.current.x; cq.y += pair.weight * pair.current.y;
      }
      cr = {cr.x / w, cr.y / w};
      cq = {cq.x / w, cq.y / w};
      frame.raw = {cq.x - cr.x, cq.y - cr.y, 0, 0};
      frame.valid = !fit;
      if (fit && fits[j]) {
        // M(x) = cq + s R (x - cr): its translation of the reference centroid.
        const double angle = degrees_to_radians(fits[j]->rotation), s = fits[j]->scale;
        const Point d{c.x - cr.x, c.y - cr.y};
        frame.raw = {cq.x + s * (std::cos(angle) * d.x - std::sin(angle) * d.y) - c.x,
                     cq.y + s * (std::sin(angle) * d.x + std::cos(angle) * d.y) - c.y, angle, std::log(s)};
        frame.valid = true;
      }
    }
    // Pass 2 (Rotation/Scale written): frames with fewer than two valid targets take the fit of
    // the nearest frame of the interval that has one (the earlier on a tie), as Track does.
    if (fit) {
      std::vector<std::ptrdiff_t> before(segment.size, -1), after(segment.size, -1);
      for (std::size_t j = 0, last = 0, seen = 0; j < segment.size; ++j) {
        if (fits[j]) { last = j; seen = 1; }
        if (seen) before[j] = std::ptrdiff_t(last);
      }
      for (std::size_t j = segment.size, next = 0, seen = 0; j-- > 0;) {
        if (fits[j]) { next = j; seen = 1; }
        if (seen) after[j] = std::ptrdiff_t(next);
      }
      for (std::size_t j = 0; j < segment.size; ++j) {
        if (fits[j] || !sampled[j]) continue;
        const auto b = before[j], a = after[j];
        if (b < 0 && a < 0) continue;
        const auto from = b >= 0 && (a < 0 || std::ptrdiff_t(j) - b <= a - std::ptrdiff_t(j)) ? std::size_t(b) : std::size_t(a);
        auto& frame = series->frames[segment.base + j];
        const double angle = degrees_to_radians(fits[from]->rotation), s = fits[from]->scale;
        // The frozen fit about this frame's own valid constellation (its centroids from pass 1).
        const TrackingFrameRef ref{segment.id, segment.first + std::int32_t(j)};
        double w{};
        Point cr{}, cq{};
        for (std::size_t k = 0; k < entries.size(); ++k) {
          if (!series->referenced[k]) continue;
          if (const auto p = track_point_at(table, *entries[k].point, ref, entries[k].keyed)) {
            const auto q = local(*p);
            const double weight = entries[k].target->weight;
            w += weight;
            cr.x += weight * refs[k].x; cr.y += weight * refs[k].y;
            cq.x += weight * q.x; cq.y += weight * q.y;
          }
        }
        cr = {cr.x / w, cr.y / w};
        cq = {cq.x / w, cq.y / w};
        const Point d{c.x - cr.x, c.y - cr.y};
        frame.raw = {cq.x + s * (std::cos(angle) * d.x - std::sin(angle) * d.y) - c.x,
                     cq.y + s * (std::sin(angle) * d.x + std::cos(angle) * d.y) - c.y, angle, std::log(s)};
        frame.valid = true;
      }
    }
    // Valid runs, unwrapped rotation and the per-run smoothing sums.
    for (std::size_t j = 0; j < segment.size;) {
      if (!series->frames[segment.base + j].valid) { ++j; continue; }
      std::size_t end = j;
      while (end < segment.size && series->frames[segment.base + end].valid) ++end;
      Params sum{}, moment{};
      for (std::size_t k = j; k < end; ++k) {
        auto& frame = series->frames[segment.base + k];
        if (k > j) {
          const double previous = series->frames[segment.base + k - 1].raw[2];
          frame.raw[2] = previous + std::remainder(frame.raw[2] - previous, 2 * std::numbers::pi);
        }
        frame.run_begin = segment.first + std::int32_t(j);
        frame.run_end = segment.first + std::int32_t(end);
        frame.sum = sum;
        frame.moment = moment;
        const double i = double(k - j);
        for (std::size_t q = 0; q < 4; ++q) { sum[q] += frame.raw[q]; moment[q] += i * frame.raw[q]; }
      }
      j = end;
    }
  }
  return series;
}

// The Smooth path at `offset` (stabilize_math.hpp, shared with perspective stabilization).
Params smoothed(const Series& series, const Series::Segment& segment, std::int32_t offset, std::int64_t radius) {
  return detail::smooth_fit<4>([&](std::int32_t at) -> const Series::Frame& {
    return series.frames[segment.base + std::size_t(at - segment.first)];
  }, offset, radius);
}

struct Settings final {
  bool position_x{}, position_y{}, rotation{}, scale{};
  bool smooth_position{}, smooth_rotation{};
  std::int64_t radius{};
};
// The full-strength correction C = K ∘ M⁻¹ (footage local) from raw motion M and kept motion K.
AffineTransform correction_of(const Params& raw, const Params& kept, Point c) noexcept {
  const double angle = kept[2] - raw[2], factor = std::exp(kept[3] - raw[3]);
  const double cs = std::cos(angle) * factor, sn = std::sin(angle) * factor;
  AffineTransform m{cs, sn, -sn, cs, 0, 0};
  const Point from{c.x + raw[0], c.y + raw[1]};
  m.tx = c.x + kept[0] - (cs * from.x - sn * from.y);
  m.ty = c.y + kept[1] - (sn * from.x + cs * from.y);
  return m;
}
// Kept motion per written component: Lock keeps none, Smooth keeps the normalized average.
Params kept_of(const Params& raw, const Params& smooth, const Params& smooth_reference, const Settings& s) noexcept {
  Params kept = raw;
  const auto pick = [&](std::size_t q, bool written, bool smooth_mode) {
    if (written) kept[q] = smooth_mode ? smooth[q] - smooth_reference[q] : 0.0;
  };
  pick(0, s.position_x, s.smooth_position);
  pick(1, s.position_y, s.smooth_position);
  pick(2, s.rotation, s.smooth_rotation);
  pick(3, s.scale, s.smooth_rotation);
  return kept;
}

// The plate's local rectangle (its source frame's corners).
std::array<Point, 4> plate(Point source_size, Point object_size) noexcept {
  return {tracking_source_to_local({0, 0}, source_size, object_size),
          tracking_source_to_local({source_size.x, 0}, source_size, object_size),
          tracking_source_to_local({source_size.x, source_size.y}, source_size, object_size),
          tracking_source_to_local({0, source_size.y}, source_size, object_size)};
}
// The smallest zoom about `centre` with which the corrected plate F(rect) covers rect (shared quad
// containment, stabilize_math.hpp); nothing when the centre leaves the corrected plate.
std::optional<double> cover_scale(const AffineTransform& f, const std::array<Point, 4>& rect, Point centre) noexcept {
  std::array<Point, 4> quad{};
  for (std::size_t i = 0; i < 4; ++i) quad[i] = transform_point(f, rect[i]);
  return detail::cover_scale(quad, rect, centre);
}
}  // namespace

StabilizeCorrection stabilize_correction(TrackConstraintLookup& lookup, const ConstraintTag& tag, const Uuid& owner) {
  StabilizeCorrection result;
  const auto& doc = lookup.document();
  const auto first = std::ranges::find_if(tag.targets, [](const auto& target) { return target.track && !target.object.empty(); });
  if (first == tag.targets.end()) { result.problem = "Pick a track"; return result; }
  const auto tracker = first->object;
  if (doc.motion_tracking.footage(tracker) != owner) {
    result.problem = "Stabilize follows tracks of a Motion Tracker inside this footage";
    return result;
  }
  const auto view = lookup.frame_of(tracker);
  if (!view.problem.empty()) { result.problem = view.problem; return result; }
  // Targets: the weighted tracks of the first tracker (one footage, one pixel space).
  std::vector<Entry> entries;
  for (const auto& target : tag.targets) {
    if (!target.track || target.object.empty()) continue;
    if (target.object != tracker) { result.target_notes.emplace_back(target.id, "Stabilize uses the tracks of one Motion Tracker"); continue; }
    const auto index = view.intent->points.index(target.track->track);
    if (!index) { result.target_notes.emplace_back(target.id, "Track deleted: pick another track"); continue; }
    const auto& point = view.intent->points[*index];
    if (view.origin && *view.origin != point.seed_frame.origin_pts) {
      result.target_notes.emplace_back(target.id, "The footage's frame numbering changed since tracking: retrack the track");
      continue;
    }
    if (!(target.weight > 0)) continue;
    entries.push_back({&target, &point, lookup.enabled_times(tracker, point)});
  }
  if (entries.empty()) {
    result.problem = result.target_notes.empty() ? "Pick a track" : result.target_notes.front().second;
    return result;
  }
  if (entries.size() > 64) { result.problem = "Stabilize follows at most 64 tracks"; return result; }
  result.note = view.note;
  if (!view.usable) return result;
  const auto& frames = view.intent->frames;
  if (!frames) { result.note = "No tracked frames yet"; return result; }
  const auto& table = *frames;
  const auto reference_seconds = (double(tag.settings.reference_frame) - double(table.origin_pts)) * table.time_base_num / table.time_base_den;
  const auto reference = table.at_time(reference_seconds);
  if (!reference) { result.problem = "The Reference Frame is not tracked: set it on a tracked frame"; return result; }
  const auto mask = tag.channels;
  // Rotation and Scale need two tracks on the Reference Frame; with one the tag stabilizes Position.
  const bool wants_fit = mask.rotation || (mask.scale_x && mask.scale_y);
  std::size_t referenced{};
  for (const auto& entry : entries) referenced += track_point_at(table, *entry.point, *reference, entry.keyed).has_value();
  const bool fit = wants_fit && referenced >= 2;
  // The series of these inputs and this Reference Frame: from the memo, else built once outside
  // the lock (a concurrent lane building the same series keeps the first one stored).
  const auto exclusion = lookup.exclusion(tracker);
  const auto find_memo = [&](std::vector<Memo>& all) {
    return std::ranges::find_if(all, [&](const Memo& value) {
      return matches(value.key, frames, exclusion, entries, view.source_size, view.object_size);
    });
  };
  std::shared_ptr<const Series> series;
  {
    const std::lock_guard lock(memo_mutex());
    auto& all = memos();
    if (const auto found = find_memo(all); found != all.end()) {
      std::rotate(all.begin(), found, std::next(found));  // most recent first
      auto& built = all.front().built;
      if (const auto hit = std::ranges::find_if(built, [&](const Built& b) { return same_reference(b, *reference, fit); });
          hit != built.end()) {
        std::rotate(built.begin(), hit, std::next(hit));
        series = built.front().series;
      }
    }
  }
  if (!series) {
    auto made = build_series(table, entries, *reference, fit, view.source_size, view.object_size);
    const std::lock_guard lock(memo_mutex());
    auto& all = memos();
    auto found = find_memo(all);
    if (found == all.end()) {
      Memo value;
      value.key.table = frames;
      value.key.exclusion = exclusion;
      value.key.source_size = view.source_size;
      value.key.object_size = view.object_size;
      for (const auto& entry : entries)
        value.key.inputs.push_back({entry.point->samples, entry.keyed, entry.point->enabled, entry.target->weight, entry.point->anchors});
      all.insert(all.begin(), std::move(value));
    } else {
      std::rotate(all.begin(), found, std::next(found));
    }
    auto& built = all.front().built;
    if (const auto hit = std::ranges::find_if(built, [&](const Built& b) { return same_reference(b, *reference, fit); });
        hit != built.end()) {
      series = hit->series;
    } else {
      series = made;
      built.insert(built.begin(), Built{*reference, fit, std::move(made), {}});
      trim(all);
    }
  }
  for (std::size_t k = 0; k < entries.size(); ++k)
    if (!series->referenced[k]) result.target_notes.emplace_back(entries[k].target->id, "No sample on the Reference Frame");
  if (std::ranges::none_of(series->referenced, [](bool on) { return on; })) {
    result.problem = "No track has a sample on the Reference Frame: set it on a tracked frame";
    return result;
  }
  const auto& reference_frame = series->frames[series->reference];
  if (!reference_frame.valid) {
    result.problem = "The Reference Frame has no stabilized sample: set it on a tracked frame";
    return result;
  }
  if (wants_fit && !fit) result.note = "Rotation and Scale need two tracks with samples on the Reference Frame";
  // Stabilize removes a uniform zoom: one Scale axis alone removes nothing.
  if (mask.scale_x != mask.scale_y) result.note = "Scale is uniform: turn on both Scale X and Scale Y to stabilize it";
  Settings settings;
  settings.position_x = mask.position_x; settings.position_y = mask.position_y;
  settings.rotation = fit && mask.rotation; settings.scale = fit && mask.scale_x && mask.scale_y;
  settings.smooth_position = tag.settings.position_mode == StabilizeMode::smooth;
  settings.smooth_rotation = tag.settings.rotation_mode == StabilizeMode::smooth;
  settings.radius = std::clamp<std::int64_t>(tag.settings.smoothing, 0, kStabilizeSmoothingMax);
  const auto* reference_segment = series->segment(reference->segment);
  const auto smooth_reference = smoothed(*series, *reference_segment, reference->offset, settings.radius);
  const auto rect = plate(view.source_size, view.object_size);
  result.centre = {(rect[0].x + rect[2].x) / 2, (rect[0].y + rect[2].y) / 2};
  // Lost targets on this frame (they drop out of the weighted mean).
  if (view.a)
    for (std::size_t k = 0; k < entries.size(); ++k)
      if (series->referenced[k] && !track_point_at(table, *entries[k].point, *view.a, entries[k].keyed))
        result.target_notes.emplace_back(entries[k].target->id, "Lost on this frame");
  // Auto Scale: one factor over the clip's source range, for these settings; it applies on every
  // frame (lost and untracked ones too), so the zoom never pops.
  if (tag.settings.auto_scale) {
    const double in = view.image->video->source_in, out = video_source_out(*view.image->video);
    const std::array<double, 6> key{double(settings.position_x) + 2 * settings.position_y + 4 * settings.rotation + 8 * settings.scale,
                                    double(settings.smooth_position) + 2 * settings.smooth_rotation, double(settings.radius), in, out,
                                    double(reference->segment)};
    const auto find_scale = [&]() -> std::optional<Scale> {
      const std::lock_guard lock(memo_mutex());
      auto& all = memos();
      const auto found = find_memo(all);
      if (found == all.end()) return std::nullopt;
      for (const auto& built : found->built)
        if (built.series == series)
          if (const auto hit = std::ranges::find(built.scales, key, &Scale::settings); hit != built.scales.end()) return *hit;
      return std::nullopt;
    };
    auto scale = find_scale();
    if (!scale) {
      // The cold factor is computed outside the lock, then stored with its series.
      Scale made{key, 1, false};
      for (const auto& segment : series->segments)
        for (std::size_t j = 0; j < segment.size; ++j) {
          const auto& frame = series->frames[segment.base + j];
          if (!frame.valid) continue;
          const auto at = table.frame(*table.segment(segment.id), segment.first + std::int32_t(j));
          if (at.end_seconds() <= in + 1e-9 || at.seconds() >= out - 1e-9) continue;
          const auto kept = kept_of(frame.raw, smoothed(*series, segment, segment.first + std::int32_t(j), settings.radius),
                                    smooth_reference, settings);
          const auto z = cover_scale(correction_of(frame.raw, kept, series->centroid), rect, result.centre);
          if (!z || *z > kAutoScaleMax) { made.limited = true; made.factor = kAutoScaleMax; }
          else made.factor = std::max(made.factor, *z);
        }
      scale = made;
      const std::lock_guard lock(memo_mutex());
      auto& all = memos();
      if (const auto found = find_memo(all); found != all.end())
        for (auto& built : found->built)
          if (built.series == series && std::ranges::find(built.scales, key, &Scale::settings) == built.scales.end()) {
            built.scales.insert(built.scales.begin(), made);
            if (built.scales.size() > kScalesPerSeries) built.scales.pop_back();
          }
    }
    result.auto_scale = scale->factor;
    if (scale->limited) result.note = "Auto Scale is limited: the stabilized plate cannot cover its frame";
  }
  // The Auto Scale zoom alone, for frames without a motion correction.
  const auto zoom_only = [&](std::string note) {
    result.note = std::move(note);
    if (result.auto_scale != 1) {
      const double z = result.auto_scale;
      result.local = AffineTransform{z, 0, 0, z, result.centre.x * (1 - z), result.centre.y * (1 - z)};
    }
    return result;
  };
  // This frame: frame A (toward B across an interpolated retime frame), or Hold.
  if (!view.a) return zoom_only("Not tracked on this frame");
  const auto* segment = series->segment(view.a->segment);
  const auto at = [&](std::int32_t offset) -> std::optional<std::array<double, 8>> {
    if (offset < segment->first || offset >= segment->first + std::int32_t(segment->size)) return std::nullopt;
    const auto& frame = series->frames[segment->base + std::size_t(offset - segment->first)];
    if (!frame.valid) return std::nullopt;
    const auto smooth = smoothed(*series, *segment, offset, settings.radius);
    return std::array{frame.raw[0], frame.raw[1], frame.raw[2], frame.raw[3], smooth[0], smooth[1], smooth[2], smooth[3]};
  };
  auto now = at(view.a->offset);
  if (now && view.b && view.b->segment == view.a->segment && view.fraction > 0)
    if (const auto next = at(view.b->offset))
      for (std::size_t q = 0; q < 8; ++q) (*now)[q] += ((*next)[q] - (*now)[q]) * view.fraction;
  if (now) {
    const double position = view.a->offset + (view.b && view.b->segment == view.a->segment ? view.fraction : 0.0);
    now = temporal_tap<8>(at, view.a->offset, position, view.shutter, *now);
  } else if (tag.settings.hold) {
    // The nearest stabilized frame of this interval (the earlier on a tie).
    for (std::int32_t d = 1; d < std::int32_t(segment->size) && !now; ++d) {
      if ((now = at(view.a->offset - d))) break;
      now = at(view.a->offset + d);
    }
    if (now) { result.held = true; result.note = "Held: lost on this frame"; }
  }
  if (!now) return zoom_only("Lost on this frame");
  const Params raw{(*now)[0], (*now)[1], (*now)[2], (*now)[3]};
  const auto kept = kept_of(raw, {(*now)[4], (*now)[5], (*now)[6], (*now)[7]}, smooth_reference, settings);
  auto correction = correction_of(raw, kept, series->centroid);
  if (result.auto_scale != 1) {
    const double z = result.auto_scale;
    const AffineTransform zoom{z, 0, 0, z, result.centre.x * (1 - z), result.centre.y * (1 - z)};
    correction = compose(zoom, correction);
  }
  result.local = correction;
  return result;
}

AffineTransform stabilize_blend(const StabilizeCorrection& correction, double strength) noexcept {
  if (!correction.local) return {};
  const auto& f = *correction.local;
  const double t = std::clamp(strength, 0.0, 1.0);
  const auto p = correction.centre;
  const auto moved = transform_point(f, p);
  const double angle = std::atan2(f.b, f.a) * t, factor = std::pow(std::hypot(f.a, f.b), t);
  const double cs = std::cos(angle) * factor, sn = std::sin(angle) * factor;
  const Point to{p.x + (moved.x - p.x) * t, p.y + (moved.y - p.y) * t};
  return {cs, sn, -sn, cs, to.x - (cs * p.x - sn * p.y), to.y - (sn * p.x + cs * p.y)};
}

std::optional<double> stabilize_strength(const ConstraintTag& tag, std::span<const ConstraintStrengthOverride> overrides) noexcept {
  const auto forced = std::ranges::find(overrides, tag.id, &ConstraintStrengthOverride::tag);
  if (forced != overrides.end()) return std::clamp(forced->strength, 0.0, 1.0);
  if (!tag.enabled) return std::nullopt;
  return tag.strength;
}

AffineTransform stabilize_graph_delta(TrackConstraintLookup& lookup, const Uuid& footage, const AffineTransform& world,
                                      std::string& error, std::span<const ConstraintStrengthOverride> overrides) {
  const auto& doc = lookup.document();
  const auto* stack = doc.object_constraints.find(footage);
  const auto active = [&](const ConstraintTag& tag) { return stabilize_strength(tag, overrides).has_value(); };
  if (!stack || std::ranges::none_of(stack->tags, [&](const ConstraintTag& tag) {
        return tag.kind == ObjectConstraintKind::stabilize && active(tag);
      }))
    return {};
  const auto unsupported = [&](std::string text) { error = std::move(text); return AffineTransform{}; };
  if (std::ranges::any_of(stack->tags, [&](const ConstraintTag& tag) { return tag.kind != ObjectConstraintKind::stabilize && active(tag); }))
    return unsupported("A Track Sample cannot follow stabilized footage that has other constraint tags");
  for (auto parent = doc.parent_of(footage); parent; parent = doc.parent_of(*parent))
    if (doc.object_constraints.find(*parent))
      return unsupported("A Track Sample cannot follow stabilized footage inside a constrained group");
  AffineTransform local{};
  for (const auto& tag : stack->tags) {
    const auto strength = stabilize_strength(tag, overrides);
    if (!strength) continue;
    // A forced Strength ignores Fields (as in the constraint pass); an ordinary one cannot sample them here.
    const bool forced = std::ranges::find(overrides, tag.id, &ConstraintStrengthOverride::tag) != overrides.end();
    if (const auto* layers = forced ? nullptr : field_layers(doc, footage)) {
      auto explicit_layers = *layers;
      for (auto& layer : explicit_layers) std::erase(layer.target_properties, std::string("*"));
      if (!field_layers_for_target(explicit_layers, constraint_tag_address(tag.id, kConstraintStrength)).empty())
        return unsupported("A Track Sample cannot follow stabilized footage whose Stabilize Strength has Fields");
    }
    const auto correction = stabilize_correction(lookup, tag, footage);
    if (correction.local) local = compose(local, stabilize_blend(correction, *strength));
  }
  const auto world_inverse = inverse(world);
  if (!world_inverse) return {};
  return compose(compose(world, local), *world_inverse);
}

std::optional<std::int64_t> stabilize_reference_now(TrackConstraintLookup& lookup, const Uuid& tracker) {
  const auto view = lookup.frame_of(tracker);
  if (!view.intent || !view.usable || !view.intent->frames) return std::nullopt;
  const auto& table = *view.intent->frames;
  if (view.a)
    if (const auto frame = table.frame(*view.a)) return frame->pts;
  return table.origin_pts + std::llround(view.seconds * table.time_base_den / table.time_base_num);
}

std::optional<std::int64_t> stabilize_nearest_tracked(TrackConstraintLookup& lookup, const Uuid& tracker,
                                                     const std::vector<Uuid>& tracks, std::int64_t pts) {
  const auto* intent = lookup.document().motion_tracking.find(tracker);
  if (!intent || !intent->frames) return std::nullopt;
  const auto& table = *intent->frames;
  std::vector<std::pair<const PointTrackIntent*, const TrackingEnabledTimes*>> points;
  for (const auto& point : intent->points)
    if (tracks.empty() || std::ranges::find(tracks, point.id) != tracks.end())
      points.emplace_back(&point, lookup.enabled_times(tracker, point));
  if (points.empty()) return std::nullopt;
  // Every table frame in time order (segments are time ordered and disjoint).
  std::vector<std::pair<std::int64_t, TrackingFrameRef>> order;
  order.reserve(table.size());
  for (const auto& segment : table.segments)
    for (std::int32_t offset = segment->first; offset < segment->end(); ++offset)
      order.emplace_back(table.frame(*segment, offset).pts, TrackingFrameRef{segment->id, offset});
  const auto tracked = [&](TrackingFrameRef ref) {
    return std::ranges::any_of(points, [&](const auto& point) {
      return track_point_at(table, *point.first, ref, point.second).has_value();
    });
  };
  // Walk outward from `pts`, the nearer side first (the earlier on a tie).
  auto right = std::size_t(std::ranges::upper_bound(order, pts, {}, &std::pair<std::int64_t, TrackingFrameRef>::first) - order.begin());
  auto left = right;  // order[left - 1] is the latest frame at or before `pts`
  while (left > 0 || right < order.size()) {
    const bool take_left = left > 0 && (right >= order.size() || pts - order[left - 1].first <= order[right].first - pts);
    const auto& candidate = take_left ? order[--left] : order[right++];
    if (tracked(candidate.second)) return candidate.first;
  }
  return std::nullopt;
}

std::optional<std::int64_t> stabilize_nearest_tracked(TrackConstraintLookup& lookup, const ConstraintTag& tag, std::int64_t pts) {
  Uuid tracker;
  std::vector<Uuid> tracks;
  for (const auto& target : tag.targets) {
    if (!target.track || target.object.empty()) continue;
    if (tracker.empty()) tracker = target.object;
    if (target.object == tracker && target.weight > 0) tracks.push_back(target.track->track);
  }
  if (tracker.empty() || tracks.empty()) return std::nullopt;
  return stabilize_nearest_tracked(lookup, tracker, tracks, pts);
}

std::optional<std::int64_t> stabilize_frame_number(const Document& document, const Uuid& tracker, std::int64_t pts) {
  const auto* intent = document.motion_tracking.find(tracker);
  const auto* image = intent ? document.raster.find_image(document.motion_tracking.footage(tracker)) : nullptr;
  if (!intent || !intent->frames || !image || !image->video || !(image->video->frames_per_second > 0)) return std::nullopt;
  const auto& table = *intent->frames;
  return std::llround((double(pts) - double(table.origin_pts)) * table.time_base_num / table.time_base_den *
                      image->video->frames_per_second);
}

std::optional<std::int64_t> stabilize_frame_pts(const Document& document, const Uuid& tracker, std::int64_t number) {
  const auto* intent = document.motion_tracking.find(tracker);
  const auto* image = intent ? document.raster.find_image(document.motion_tracking.footage(tracker)) : nullptr;
  if (!intent || !intent->frames || !image || !image->video || !(image->video->frames_per_second > 0)) return std::nullopt;
  const auto& table = *intent->frames;
  const double seconds = double(number) / image->video->frames_per_second;
  if (const auto ref = table.at_time(seconds))
    if (const auto frame = table.frame(*ref); frame && stabilize_frame_number(document, tracker, frame->pts) == number)
      return frame->pts;
  return table.origin_pts + std::llround(seconds * table.time_base_den / table.time_base_num);
}

std::uint64_t stabilize_series_builds() noexcept { return series_builds.load(std::memory_order_relaxed); }

std::size_t stabilize_memo_bytes() noexcept {
  const std::lock_guard lock(memo_mutex());
  std::size_t bytes{};
  for (const auto& memo : memos())
    for (const auto& built : memo.built) bytes += built.series->bytes();
  return bytes;
}
}  // namespace vecto::core
