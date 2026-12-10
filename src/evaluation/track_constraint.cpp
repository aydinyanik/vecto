#include "vecto/core/track_constraint.hpp"
#include "vecto/core/solved_camera_frame.hpp"

#include "vecto/core/animation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/playback_cache.hpp"
#include "vecto/core/tracking_enabled.hpp"
#include "vecto/core/video_retime_draw.hpp"
#include "vecto/core/video_time_map.hpp"

#include <algorithm>
#include <limits>
#include <atomic>
#include <bit>
#include <deque>
#include <cmath>
#include <mutex>
#include <tuple>
#include <unordered_map>

namespace vecto::core {
namespace {
// Fractions this close to a sample select it directly (the retimed draw's rule).
constexpr double kExactFraction = 1. / 1024;

// Keyed Enabled of a tracker's tracks on its footage's source frames (tracking_exclusion):
// sampled at every timeline frame of the clip, so it is memoized across passes and lanes for
// unchanged inputs (the authored revision, the footage timing, the Enabled keys).
struct ExclusionMemo final {
  Uuid tracker;
  std::uint64_t revision{};
  double fps{};
  VideoIntent video;
  const void* cadence{};
  std::vector<std::tuple<std::uint32_t, double, bool>> keys;
  std::shared_ptr<const TrackingExclusion> value;
};
std::mutex& memo_mutex() { static std::mutex mutex; return mutex; }
std::vector<ExclusionMemo>& memo_entries() { static std::vector<ExclusionMemo> entries; return entries; }
constexpr std::size_t kMemoEntries = 8;

// Where the clip's mapping places a timeline frame on the tracker's table: the draw's mapping
// (video_frame_correspondence), keeping the mapped source for the fraction toward frame B.
struct Located final {
  bool shown{}, pending{};
  double seconds{};  // the source time frame A shows
  std::optional<TrackingFrameRef> a, b;
  SourceFrameId a_frame, b_frame;
  double fraction{};  // toward B when the clip interpolates between frames
  double position{};  // A's offset plus the raw fraction through A (shutter offsets compare it)
};
Located locate(const Document& doc, const ImageIntent& image, const VideoCadence* cadence, const TrackingFrameTable* table,
               double fps, double frame) {
  Located result;
  const auto mapped = video_time_sample(doc, image, frame / fps);
  if (!mapped) return result;
  result.shown = true;
  const auto& retime = image.video->retime;
  const auto correspondence = video_cadence_correspondence(mapped->source, retime.remove_duplicates, cadence);
  if (correspondence.pending) { result.pending = true; return result; }
  result.seconds = correspondence.source;
  if (!table) return result;
  result.a = table->at_time(result.seconds);
  if (!result.a) return result;
  const auto* segment = table->segment(result.a->segment);
  result.a_frame = table->frame(*segment, result.a->offset);
  result.position = result.a->offset;
  double begin = result.a_frame.seconds(), end = result.a_frame.end_seconds(), next = end;
  if (correspondence.respaced) {
    if (!(correspondence.end > correspondence.begin)) return result;  // the last unique sample holds
    begin = correspondence.begin; end = correspondence.end; next = correspondence.next;
  }
  if (!(end > begin)) return result;
  const double fraction = std::clamp((mapped->source - begin) / (end - begin), 0., 1.);
  result.position += fraction;
  if (retime.interpolation == VideoInterpolation::nearest || fraction < kExactFraction) return result;
  result.b = table->at_time(next);
  if (!result.b) return result;  // the final sample has no successor: hold it
  if (const auto* following = table->segment(result.b->segment)) result.b_frame = table->frame(*following, result.b->offset);
  else { result.b.reset(); return result; }
  if (fraction > 1 - kExactFraction) {
    // Frame B is shown whole.
    result.a = result.b; result.a_frame = result.b_frame; result.b.reset();
    return result;
  }
  result.fraction = fraction;
  return result;
}
}  // namespace

struct TrackConstraintLookup::Tracker final {
  const MotionTrackerIntent* intent{};
  const ImageIntent* image{};
  Uuid footage;
  std::string problem;  // structural: every target of this tracker fails with it
  std::string note;     // ordinary: no sample this frame (or followed with this note)
  bool usable{};        // samples can be read this frame
  std::optional<std::int64_t> origin;  // the footage's current frame origin, when its source knows it
  Point source_size{}, object_size{};
  double fps{};
  double seconds{};     // the source time frame A shows
  const TrackingSegment* segment{};
  std::optional<TrackingFrameRef> a, b;
  std::int64_t a_pts{}, b_pts{};
  SourceFrameId a_frame, b_frame;
  double fraction{};  // toward frame B across an interpolated retime frame
  double position{};  // frame A's offset, plus the fraction when the draw interpolates toward B
  TemporalOffset shutter;  // a motion probe's offset from its shutter centre
  bool animation_checked{};
  TrackingEnabledAnimation animated;
  std::shared_ptr<const TrackingExclusion> exclusion;
  std::shared_ptr<const VideoCadence> cadence;
  std::deque<std::pair<const Document*, TrackingPlateWarp>> warps;  // plate warps by evaluated document (stable references)
};

TrackConstraintLookup::TrackConstraintLookup(const Document& sampled, double frame, const Document* authored,
                                             bool final_quality, std::optional<double> shutter_center,
                                             std::stop_token stop)
    : doc_(sampled), authored_(authored), frame_(frame), final_quality_(final_quality), shutter_center_(shutter_center),
      stop_(std::move(stop)) {}
TrackConstraintLookup::~TrackConstraintLookup() = default;

TrackConstraintLookup::Tracker& TrackConstraintLookup::tracker(const Uuid& id) {
  auto& slot = trackers_[id];
  if (slot) return *slot;
  slot = std::make_unique<Tracker>();
  auto& t = *slot;
  t.intent = doc_.motion_tracking.find(id);
  if (!t.intent) { t.problem = "The target is not a Motion Tracker"; return t; }
  t.footage = doc_.motion_tracking.footage(id);
  t.image = t.footage.empty() ? nullptr : doc_.raster.find_image(t.footage);
  if (!t.image || !t.image->video) { t.problem = "The Motion Tracker is not inside a video"; return t; }
  if (t.image->video_source) t.origin = t.image->video_source->frame_origin();
  switch (tracking_validity(*t.intent, t.image)) {
    case TrackingValidity::invalid: t.problem = "The footage no longer matches its tracks (size or orientation)"; return t;
    case TrackingValidity::outdated: t.note = "The footage changed since tracking"; break;
    default: break;
  }
  if (doc_.enabled_of(id) == std::optional{false}) { t.note = "The Motion Tracker is disabled"; return t; }
  if (!t.intent->source.width || !t.intent->source.height || !(t.image->width > 0) || !(t.image->height > 0)) {
    t.note = "No tracked frames yet";
    return t;
  }
  t.source_size = {double(t.intent->source.width), double(t.intent->source.height)};
  t.object_size = {t.image->width, t.image->height};
  const auto* board = doc_.owning_artboard(t.footage);
  t.fps = board ? doc_.timeline(board->id).fps : doc_.timeline().fps;
  if (!(t.fps > 0)) { t.note = "The timeline has no frame rate"; return t; }
  const auto& retime = t.image->video->retime;
  // The draw's duplicate-frame cadence: final quality (export) and background lanes wait for it
  // like the draw does (hierarchy footage draw); no cadence (unsupported) plays the source as is.
  if (retime.remove_duplicates && t.image->video_source)
    t.cadence = t.image->video_source->cadence(final_quality_ || PlaybackCache::on_worker(), stop_);
  const auto* table = t.intent->frames.get();
  // A motion probe keeps its shutter centre's frame identity (spec 12.3).
  const auto centre = shutter_center_ && std::abs(*shutter_center_ - frame_) > 1e-9 ? shutter_center_ : std::nullopt;
  const auto located = locate(doc_, *t.image, t.cadence.get(), table, t.fps, centre.value_or(frame_));
  if (!located.shown) { t.note = "The footage is not shown on this frame"; return t; }
  if (located.pending) { t.note = "Footage timing pending"; return t; }
  t.seconds = located.seconds;
  t.usable = true;
  if (!table || !located.a) return t;  // seeds only: their keys are the samples
  t.a = located.a;
  t.segment = table->segment(t.a->segment);
  t.a_frame = located.a_frame;
  t.a_pts = t.a_frame.pts;
  if (located.b) {
    t.b = located.b; t.b_frame = located.b_frame; t.b_pts = t.b_frame.pts; t.fraction = located.fraction;
  }
  t.position = t.a->offset + (t.b && t.b->segment == t.a->segment ? t.fraction : 0.0);
  if (centre) {
    const auto tap = locate(doc_, *t.image, t.cadence.get(), table, t.fps, frame_);
    const auto middle = locate(doc_, *t.image, t.cadence.get(), table, t.fps, (*centre + frame_) / 2);
    // Never across another tracked interval, a frame the clip does not show or pending timing.
    if (tap.a && middle.a && tap.a->segment == t.a->segment && middle.a->segment == t.a->segment)
      t.shutter = temporal_offset(located.position, middle.position, tap.position);
    else
      t.shutter.hold = true;
  }
  return t;
}

const TrackingEnabledTimes* TrackConstraintLookup::keyed(Tracker& t, const PointTrackIntent& point) {
  if (!t.animation_checked) {
    t.animation_checked = true;
    // The authored document holds the animation (the sampled one carries its values at this frame).
    t.animated = tracking_enabled_animation(authored_ ? *authored_ : doc_, t.intent->owner);
  }
  if (t.animated.empty() || !t.animated.contains(point.id)) return nullptr;
  if (!t.exclusion) {
    const auto& source = authored_ ? *authored_ : doc_;
    const auto* image = source.raster.find_image(t.footage);
    if (!image || !image->video) image = t.image;
    std::vector<std::tuple<std::uint32_t, double, bool>> keys;
    for (const auto& [id, track] : t.animated)
      for (const auto& key : track->keys) {
        const auto* flag = std::get_if<bool>(&key.value);
        keys.emplace_back(id.handle(), key.frame, flag ? *flag : false);
      }
    std::ranges::sort(keys);
    const auto revision = source.mutation_revision();
    {
      const std::lock_guard lock(memo_mutex());
      auto& entries = memo_entries();
      const auto found = std::ranges::find_if(entries, [&](const ExclusionMemo& memo) {
        return memo.tracker == t.intent->owner && memo.revision == revision && memo.fps == t.fps &&
               memo.cadence == t.cadence.get() && memo.keys == keys && memo.video == *image->video;
      });
      if (found != entries.end()) {
        t.exclusion = found->value;
        std::rotate(entries.begin(), found, std::next(found));  // most recent first
      }
    }
    if (!t.exclusion) {
      t.exclusion = std::make_shared<const TrackingExclusion>(
          tracking_exclusion(source, *image, t.intent->owner, t.fps, t.cadence.get()));
      const std::lock_guard lock(memo_mutex());
      auto& entries = memo_entries();
      entries.insert(entries.begin(),
                     ExclusionMemo{t.intent->owner, revision, t.fps, *image->video, t.cadence.get(), std::move(keys), t.exclusion});
      if (entries.size() > kMemoEntries) entries.pop_back();
    }
  }
  return t.exclusion->times(point.id);
}

Uuid TrackConstraintLookup::footage(const Uuid& id) { return tracker(id).footage; }

std::optional<Point> TrackConstraintLookup::to_local(const Uuid& id, Point source) {
  const auto& t = tracker(id);
  if (!(t.source_size.x > 0) || !(t.source_size.y > 0)) return std::nullopt;
  return tracking_source_to_local(source, t.source_size, t.object_size);
}

const TrackingPlateWarp& TrackConstraintLookup::plate_warp(const Uuid& id, const Document* evaluated) {
  auto& t = tracker(id);
  const auto* document = evaluated ? evaluated : &doc_;
  const auto found = std::ranges::find(t.warps, document, &std::pair<const Document*, TrackingPlateWarp>::first);
  if (found != t.warps.end()) return found->second;
  t.warps.emplace_back(document, t.footage.empty() ? TrackingPlateWarp{} : tracking_plate_warp(*document, t.footage));
  return t.warps.back().second;
}

std::optional<Point> TrackConstraintLookup::to_displayed(const Uuid& id, Point source, std::string* problem, const Document* evaluated) {
  const auto local = to_local(id, source);
  if (!local) return std::nullopt;
  const auto& plate = plate_warp(id, evaluated);
  if (!plate.problem.empty()) {
    if (problem) *problem = plate.problem;
    return std::nullopt;
  }
  return plate.to_displayed(*local);
}

namespace {
// A track's valid, included stored sample at one table frame.
std::optional<Point> sample_at(const TrackingFrameTable* table, const PointTrackIntent& point, TrackingFrameRef ref,
                               std::int64_t pts, const SourceFrameId& frame, const TrackingEnabledTimes* keyed) {
  if (!table || !point.samples) return std::nullopt;
  const auto* sample = tracking_sample_at(*point.samples, ref, pts);
  if (!sample || !sample->valid() || tracking_excluded(point, keyed, frame)) return std::nullopt;
  return sample->position();
}
}  // namespace

std::optional<Point> track_point_at(const TrackingFrameTable& table, const PointTrackIntent& point, TrackingFrameRef ref,
                                    const TrackingEnabledTimes* keyed) {
  const auto* segment = table.segment(ref.segment);
  if (!segment || ref.offset < segment->first || ref.offset >= segment->end()) return std::nullopt;
  const auto frame = table.frame(*segment, ref.offset);
  if (const auto stored = sample_at(&table, point, ref, frame.pts, frame, keyed)) return stored;
  if (point.samples && tracking_run_at(*point.samples, ref, frame.pts)) return std::nullopt;
  // A key is authoritative on its own frame (a placed seed has no tracked sample yet).
  for (const auto& anchor : point.anchors)
    if (anchor.frame == frame && !tracking_excluded(point, keyed, anchor.frame)) return anchor.position;
  return std::nullopt;
}

TrackFrame TrackConstraintLookup::frame_of(const Uuid& id) {
  const auto& t = tracker(id);
  TrackFrame view;
  view.intent = t.intent;
  view.image = t.image;
  view.problem = t.problem;
  view.note = t.note;
  view.usable = t.usable;
  view.origin = t.origin;
  view.segment = t.segment;
  view.a = t.a;
  view.b = t.b;
  view.fraction = t.fraction;
  view.shutter = t.shutter;
  view.seconds = t.seconds;
  view.source_size = t.source_size;
  view.object_size = t.object_size;
  return view;
}

const TrackingEnabledTimes* TrackConstraintLookup::enabled_times(const Uuid& id, const PointTrackIntent& point) {
  auto& t = tracker(id);
  return t.intent && t.problem.empty() ? keyed(t, point) : nullptr;
}

std::shared_ptr<const TrackingExclusion> TrackConstraintLookup::exclusion(const Uuid& id) { return tracker(id).exclusion; }

TrackTargetSample TrackConstraintLookup::sample(const ConstraintTarget& target, bool hold, TrackCorners* corners, bool solved) {
  TrackTargetSample result;
  if (!target.track || target.object.empty()) { result.problem = "Pick a track"; return result; }
  auto& t = tracker(target.object);
  if (!t.problem.empty()) { result.problem = t.problem; return result; }
  const auto index = t.intent->points.index(target.track->track);
  if (!index) { result.problem = "Track deleted: pick another track"; return result; }
  const auto& point = t.intent->points[*index];
  // The markers' rule: a re-trimmed sequence keeps its frame identities but moves its clip-time
  // origin; observations are never applied against a differently numbered plate.
  if (t.origin && *t.origin != point.seed_frame.origin_pts) {
    result.problem = "The footage's frame numbering changed since tracking: retrack the track";
    return result;
  }
  result.note = t.note;
  if (!t.usable) return result;
  const auto attached = [&](Point p) { return Point{p.x + point.attach.x, p.y + point.attach.y}; };
  const auto* table = t.intent->frames.get();
  if (solved && !point.surface) {
    // Use Solved Point: the landmark through the solved camera (solved_track.cpp).
    if (const auto reprojected = solved_track_source(*t.intent, frame_of(target.object), point.id, hold, result.note)) {
      result.valid = true;
      result.quality = 1;
      result.source = attached(*reprojected);
      return result;
    }
  }
  const auto* keyed_times = keyed(t, point);
  // A surface's corners travel with the sample the result reports (surface_corners below).
  const bool surface = corners && point.surface;
  std::optional<TrackCorners> quad;
  const auto stored_corners = [&](TrackingFrameRef ref, std::int64_t pts) {
    return surface && point.samples ? tracking_corners_at(*point.samples, ref, pts) : std::nullopt;
  };
  std::optional<Point> now;
  if (t.a) now = sample_at(table, point, *t.a, t.a_pts, t.a_frame, keyed_times);
  if (now) {
    result.quality = tracking_sample_at(*point.samples, *t.a, t.a_pts)->quality();
    quad = stored_corners(*t.a, t.a_pts);
  }
  if (!now && (!t.a || !point.samples || !tracking_run_at(*point.samples, *t.a, t.a_pts))) {
    // A key is authoritative on its own frame (a placed seed has no tracked sample yet).
    for (const auto& anchor : point.anchors)
      if (t.seconds >= anchor.frame.seconds() - 1e-7 && t.seconds < anchor.frame.end_seconds() - 1e-7 &&
          !tracking_excluded(point, keyed_times, anchor.frame)) {
        now = anchor.position;
        if (surface) quad = anchor.corners;
        result.quality = 1;
        break;
      }
  }
  if (now) {
    if (t.b && t.fraction > 0) {
      // Frame B resolves like frame A: its stored sample, else a key on a frame without a run, so
      // the corners interpolate toward a key-only frame B together with the position.
      auto next = sample_at(table, point, *t.b, t.b_pts, t.b_frame, keyed_times);
      auto later = next ? stored_corners(*t.b, t.b_pts) : std::nullopt;
      if (!next && (!point.samples || !tracking_run_at(*point.samples, *t.b, t.b_pts)))
        for (const auto& anchor : point.anchors)
          if (anchor.frame == t.b_frame && !tracking_excluded(point, keyed_times, anchor.frame)) {
            next = anchor.position;
            if (surface) later = anchor.corners;
            break;
          }
      if (next) {
        if (quad && later)
          for (std::size_t i = 0; i < 4; ++i)
            (*quad)[i] = {(*quad)[i].x + ((*later)[i].x - (*quad)[i].x) * t.fraction,
                          (*quad)[i].y + ((*later)[i].y - (*quad)[i].y) * t.fraction};
        now = Point{now->x + (next->x - now->x) * t.fraction, now->y + (next->y - now->y) * t.fraction};
      }
    }
    const auto centre = *now;
    // A shutter tap moves along the interval's path from the centre's sample (spec 12.3).
    if ((t.shutter.delta != 0 && !t.shutter.hold) && t.a && t.segment) {
      const auto segment = t.a->segment;
      const auto path = [&](std::int32_t offset) -> std::optional<std::array<double, 2>> {
        const auto p = track_point_at(*table, point, {segment, offset}, keyed_times);
        if (!p) return std::nullopt;
        return std::array{p->x, p->y};
      };
      const auto moved = temporal_tap<2>(path, t.a->offset, t.position, t.shutter, {now->x, now->y});
      now = Point{moved[0], moved[1]};
    }
    result.valid = true;
    result.source = attached(*now);
    // A shutter tap moves the plane with its centre (the tap's translation; spec 12.3).
    if (quad && corners)
      for (std::size_t i = 0; i < 4; ++i) (*corners)[i] = {(*quad)[i].x + now->x - centre.x, (*quad)[i].y + now->y - centre.y};
    return result;
  }
  // Excluded: Enabled off here (keyed or base), or a sample stored as excluded when tracked.
  const auto* stored = t.a && point.samples ? tracking_sample_at(*point.samples, *t.a, t.a_pts) : nullptr;
  const bool excluded = t.a && ((stored && stored->excluded()) || tracking_excluded(point, keyed_times, t.a_frame));
  if (hold && t.a && t.segment && point.samples) {
    // The nearest valid, included sample of this tracked interval (segment); earlier on a tie.
    const auto& runs = point.samples->runs;
    const auto seg = t.a->segment;
    const auto offset = t.a->offset;
    const auto after = std::ranges::upper_bound(runs, t.a_pts, {}, &TrackRun::begin_pts);
    const auto usable = [&](const TrackRun& run, std::int32_t at) {
      const auto& value = run.samples[static_cast<std::size_t>(at - run.first)];
      return value.valid() && !tracking_excluded(point, keyed_times, table->frame(*t.segment, at));
    };
    std::optional<std::pair<std::int32_t, Point>> before, later;
    for (auto run = after; run != runs.begin();) {
      --run;
      if (run->segment != seg) break;
      const auto last = run->first + static_cast<std::int32_t>(run->samples.size()) - 1;
      for (auto at = std::min(offset - 1, last); at >= run->first; --at)
        if (usable(*run, at)) { before = {at, run->samples[static_cast<std::size_t>(at - run->first)].position()}; break; }
      if (before) break;
    }
    for (auto run = after == runs.begin() ? runs.begin() : std::prev(after); run != runs.end(); ++run) {
      if (run->segment != seg) { if (run->begin_pts > t.a_pts) break; continue; }
      const auto end = run->first + static_cast<std::int32_t>(run->samples.size());
      // A later sample wins only when strictly nearer than the earlier one (ties go earlier).
      const auto limit = before ? std::min(end, offset + (offset - before->first)) : end;
      for (auto at = std::max(offset + 1, run->first); at < limit; ++at)
        if (usable(*run, at)) { later = {at, run->samples[static_cast<std::size_t>(at - run->first)].position()}; break; }
      if (later || limit < end) break;
    }
    const auto* chosen = before && (!later || offset - before->first <= later->first - offset) ? &*before
                         : later ? &*later : nullptr;
    if (chosen) {
      result.valid = result.held = true;
      result.source = attached(chosen->second);
      if (surface)
        if (const auto held = stored_corners({seg, chosen->first}, table->frame(*t.segment, chosen->first).pts)) *corners = *held;
      result.note = excluded ? "Held: excluded on this frame" : "Held: lost on this frame";
      return result;
    }
  }
  if (result.note.empty()) result.note = excluded ? "Excluded on this frame" : "Lost on this frame";
  return result;
}

std::optional<TrackFit> track_similarity(const std::vector<TrackFitPair>& pairs) {
  if (pairs.size() < 2) return std::nullopt;
  double total{};
  Point r{}, c{};
  for (const auto& pair : pairs) {
    total += pair.weight;
    r.x += pair.weight * pair.reference.x; r.y += pair.weight * pair.reference.y;
    c.x += pair.weight * pair.current.x; c.y += pair.weight * pair.current.y;
  }
  if (!(total > 0)) return std::nullopt;
  r = {r.x / total, r.y / total};
  c = {c.x / total, c.y / total};
  double dot{}, cross{}, spread{};
  for (const auto& pair : pairs) {
    const Point p{pair.reference.x - r.x, pair.reference.y - r.y}, q{pair.current.x - c.x, pair.current.y - c.y};
    dot += pair.weight * (p.x * q.x + p.y * q.y);
    cross += pair.weight * (p.x * q.y - p.y * q.x);
    spread += pair.weight * (p.x * p.x + p.y * p.y);
  }
  if (!(spread / total > 1e-6)) return std::nullopt;  // coincident references (under 1/1000 px apart)
  const double scale = std::hypot(dot, cross) / spread;
  if (!(scale > 1e-9) || !std::isfinite(scale)) return std::nullopt;
  return TrackFit{std::atan2(cross, dot) * 180 / 3.14159265358979323846, scale, false};
}

namespace {
// Frames of one tracked interval where a tag's fit entries give a fit (two or more valid,
// included samples whose references are not coincident): sorted, disjoint [begin, end)
// offsets. Memoized across passes and lanes per (frame table, interval, entries) identity: the
// frozen fit then costs O(log runs) per frame whatever the interval's length. Identities are
// weak (owner-compared, so an address is never reused while an entry names it, and a dropped
// track's samples are freed), so the memo retains only its own runs.
using FitRuns = std::vector<std::pair<std::int32_t, std::int32_t>>;
struct FitMemo final {
  struct Entry final {
    std::weak_ptr<const TrackSamples> samples;
    const TrackingEnabledTimes* keyed{};  // owned by `exclusion`
    bool enabled{};
    Point reference{};
    double weight{};
  };
  std::weak_ptr<const TrackingFrameTable> table;
  std::uint32_t segment{};
  std::weak_ptr<const TrackingExclusion> exclusion;
  Point source_size{}, object_size{};
  std::vector<Entry> entries;
  std::shared_ptr<const FitRuns> runs;
  [[nodiscard]] std::size_t bytes() const noexcept {
    return sizeof(FitMemo) + entries.size() * sizeof(Entry) + (runs ? runs->size() * sizeof(FitRuns::value_type) : 0);
  }
};
std::mutex& fit_memo_mutex() { static std::mutex mutex; return mutex; }
std::vector<FitMemo>& fit_memo_entries() { static std::vector<FitMemo> entries; return entries; }
constexpr std::size_t kFitMemoEntries = 16;
constexpr std::size_t kFitMemoBytes = std::size_t{4} << 20;
// Fit attempts per frozen frame: a fit-capable frame fails only when the current attach points
// of its valid targets coincide (the tracks sit on one point), so a few attempts always suffice.
constexpr int kFitAttempts = 32;
std::atomic<std::uint64_t> fit_probes{0};
template <class T>
bool same_owner(const std::weak_ptr<T>& a, const std::shared_ptr<T>& b) noexcept {
  return !a.owner_before(b) && !b.owner_before(a);
}
}  // namespace

std::uint64_t track_fit_probe_count() noexcept { return fit_probes.load(std::memory_order_relaxed); }

std::optional<TrackFit> TrackConstraintLookup::fit(const ConstraintTag& tag) {
  if (const auto found = fits_.find(tag.id); found != fits_.end()) return found->second;
  auto& slot = fits_[tag.id];
  // The first followed tracker's targets: references and samples share its source pixels.
  const auto first = std::ranges::find_if(tag.targets, [](const auto& target) { return target.track && !target.object.empty(); });
  if (first == tag.targets.end()) return slot;
  auto& t = tracker(first->object);
  if (!t.problem.empty() || !t.usable) return slot;
  struct Entry final {
    const ConstraintTarget* target;
    const PointTrackIntent* point;
    const TrackingEnabledTimes* keyed;
  };
  std::vector<Entry> entries;
  for (const auto& target : tag.targets) {
    if (!target.track || target.object != first->object || !(target.weight > 0)) continue;
    const auto index = t.intent->points.index(target.track->track);
    if (!index) continue;
    const auto& point = t.intent->points[*index];
    if (t.origin && *t.origin != point.seed_frame.origin_pts) continue;  // sample()'s numbering rule
    entries.push_back({&target, &point, keyed(t, point)});
  }
  // Surface Follow: a surface target with captured corners fits alone from its four corner pairs.
  const auto surface_entry = [](const Entry& entry) { return entry.point->surface && entry.target->track->corners.has_value(); };
  const bool surfaces = std::ranges::any_of(entries, surface_entry);
  if ((entries.size() < 2 && !surfaces) || entries.size() > 64) return slot;
  const auto local = [&](Point p) { return tracking_source_to_local(p, t.source_size, t.object_size); };
  // References that coincide give no fit on any frame (similarity's rule): no scan at all.
  const auto spread = [&](std::uint64_t mask) {
    double total{};
    Point r{};
    for (std::size_t i = 0; i < entries.size(); ++i)
      if (mask >> i & 1) {
        const auto p = local(entries[i].target->track->reference);
        total += entries[i].target->weight; r.x += entries[i].target->weight * p.x; r.y += entries[i].target->weight * p.y;
      }
    if (!(total > 0)) return false;
    r = {r.x / total, r.y / total};
    double sum{};
    for (std::size_t i = 0; i < entries.size(); ++i)
      if (mask >> i & 1) {
        const auto p = local(entries[i].target->track->reference);
        sum += entries[i].target->weight * ((p.x - r.x) * (p.x - r.x) + (p.y - r.y) * (p.y - r.y));
      }
    return sum / total > 1e-6;
  };
  const std::uint64_t all = entries.size() == 64 ? ~std::uint64_t{} : (std::uint64_t{1} << entries.size()) - 1;
  if (!surfaces && !spread(all)) return slot;
  std::vector<TrackFitPair> pairs;
  for (const auto& entry : entries) {
    if (surface_entry(entry)) {
      // Corner pairs of the surface's own sample (held under Hold, as its position is). A valid
      // sample without stored corners gives no pairs (never a fit to unset zeros).
      constexpr double unset = std::numeric_limits<double>::quiet_NaN();
      TrackCorners corners{{{unset, unset}, {unset, unset}, {unset, unset}, {unset, unset}}};
      if (const auto now = sample(*entry.target, tag.settings.hold, &corners);
          now.valid && std::ranges::all_of(corners, [](Point p) { return std::isfinite(p.x) && std::isfinite(p.y); }))
        for (std::size_t i = 0; i < 4; ++i)
          pairs.push_back({local((*entry.target->track->corners)[i]), local(corners[i]), entry.target->weight / 4});
      continue;
    }
    const auto now = sample(*entry.target, false);
    if (now.valid) pairs.push_back({local(entry.target->track->reference), local(now.source), entry.target->weight});
  }
  if ((slot = track_similarity(pairs))) return slot;
  // A surface's own Hold covers its losses; the frozen two-track fit is the point-track rule.
  if (surfaces) return slot;
  // Frozen: the fit of the nearest frame of this interval where two targets are valid.
  const auto* table = t.intent->frames.get();
  if (!table || !t.a || !t.segment) return slot;
  const auto& segment = *t.segment;
  const auto offset = t.a->offset;
  // The interval's fit-capable frames, from the memo or one pass over the entries' samples.
  const bool any_keyed = std::ranges::any_of(entries, [](const Entry& entry) { return entry.keyed != nullptr; });
  const auto exclusion = any_keyed ? t.exclusion : std::shared_ptr<const TrackingExclusion>{};
  const auto matches = [&](const FitMemo& memo) {
    if (memo.segment != segment.id || memo.source_size != t.source_size || memo.object_size != t.object_size ||
        memo.entries.size() != entries.size() || !same_owner(memo.table, t.intent->frames) || !same_owner(memo.exclusion, exclusion))
      return false;
    for (std::size_t i = 0; i < entries.size(); ++i) {
      const auto& a = memo.entries[i];
      const auto& b = entries[i];
      if (a.keyed != b.keyed || a.enabled != b.point->enabled || a.reference != b.target->track->reference ||
          a.weight != b.target->weight || !same_owner(a.samples, b.point->samples))
        return false;
    }
    return true;
  };
  std::shared_ptr<const FitRuns> runs;
  {
    const std::lock_guard lock(fit_memo_mutex());
    auto& memos = fit_memo_entries();
    if (const auto found = std::ranges::find_if(memos, matches); found != memos.end()) {
      runs = found->runs;
      std::rotate(memos.begin(), found, std::next(found));  // most recent first
    }
  }
  if (!runs) {
    // Which entries are valid on each frame of the interval (bit i: entry i), from each entry's
    // runs of this interval; fewer than two entries with samples here give no frame at all.
    std::vector<std::uint64_t> masks;
    std::size_t sampled{};
    for (const auto& entry : entries)
      if (entry.point->samples && (entry.keyed || entry.point->enabled) &&
          std::ranges::any_of(entry.point->samples->runs, [&](const TrackRun& run) { return run.segment == segment.id; }))
        ++sampled;
    if (sampled >= 2) {
      masks.assign(segment.frames.size(), 0);
      std::uint64_t visited{};
      for (std::size_t i = 0; i < entries.size(); ++i) {
        const auto& entry = entries[i];
        if (!entry.point->samples || (!entry.keyed && !entry.point->enabled)) continue;
        for (const auto& run : entry.point->samples->runs) {
          if (run.segment != segment.id) continue;
          for (std::size_t j = 0; j < run.samples.size(); ++j) {
            const auto q = run.first + static_cast<std::int32_t>(j);
            if (q < segment.first || q >= segment.end()) continue;
            ++visited;
            if (!run.samples[j].valid() || (entry.keyed && tracking_frame_excluded(*entry.keyed, table->frame(segment, q)))) continue;
            masks[static_cast<std::size_t>(q - segment.first)] |= std::uint64_t{1} << i;
          }
        }
      }
      fit_probes.fetch_add(visited, std::memory_order_relaxed);
    }
    auto built = std::make_shared<FitRuns>();
    std::unordered_map<std::uint64_t, bool> capable;
    for (std::size_t k = 0; k < masks.size(); ++k) {
      const auto mask = masks[k];
      if (std::popcount(mask) < 2) continue;
      auto [known, added] = capable.try_emplace(mask, false);
      if (added) known->second = spread(mask);
      if (!known->second) continue;
      const auto q = segment.first + static_cast<std::int32_t>(k);
      if (!built->empty() && built->back().second == q) ++built->back().second;
      else built->emplace_back(q, q + 1);
    }
    runs = built;
    FitMemo memo{t.intent->frames, segment.id, exclusion, t.source_size, t.object_size, {}, runs};
    for (const auto& entry : entries)
      memo.entries.push_back({entry.point->samples, entry.keyed, entry.point->enabled, entry.target->track->reference, entry.target->weight});
    const std::lock_guard lock(fit_memo_mutex());
    auto& memos = fit_memo_entries();
    memos.insert(memos.begin(), std::move(memo));
    std::size_t bytes{};
    for (std::size_t i = 0; i < memos.size(); ++i) {
      bytes += memos[i].bytes();
      if (i > 0 && (i >= kFitMemoEntries || bytes > kFitMemoBytes)) { memos.resize(i); break; }
    }
  }
  if (runs->empty()) return slot;
  const auto at = [&](std::int32_t q) -> std::optional<TrackFit> {
    fit_probes.fetch_add(1, std::memory_order_relaxed);
    const auto frame = table->frame(segment, q);
    pairs.clear();
    for (const auto& entry : entries)
      if (const auto p = sample_at(table, *entry.point, {segment.id, q}, frame.pts, frame, entry.keyed))
        pairs.push_back({local(entry.target->track->reference),
                         local({p->x + entry.point->attach.x, p->y + entry.point->attach.y}), entry.target->weight});
    return track_similarity(pairs);
  };
  // Outward from this frame over the capable frames (never this frame): the nearer first, the
  // earlier on a tie.
  const auto& spans = *runs;
  const auto above = std::ranges::upper_bound(spans, offset, {}, &FitRuns::value_type::first);
  // lo: the run and frame below `offset`; hi: above it.
  auto lo_run = static_cast<std::ptrdiff_t>(above - spans.begin()) - 1;
  std::int32_t lo = lo_run >= 0 ? std::min(offset - 1, spans[std::size_t(lo_run)].second - 1) : 0;
  if (lo_run >= 0 && lo < spans[std::size_t(lo_run)].first) { --lo_run; if (lo_run >= 0) lo = spans[std::size_t(lo_run)].second - 1; }
  auto hi_run = static_cast<std::ptrdiff_t>(above - spans.begin());
  std::int32_t hi{};
  if (hi_run > 0 && offset + 1 < spans[std::size_t(hi_run - 1)].second) { --hi_run; hi = offset + 1; }
  else if (hi_run < std::ssize(spans)) hi = spans[std::size_t(hi_run)].first;
  for (int attempt = 0; attempt < kFitAttempts && (lo_run >= 0 || hi_run < std::ssize(spans)); ++attempt) {
    const bool lower = lo_run >= 0 && (hi_run >= std::ssize(spans) || offset - lo <= hi - offset);
    const auto q = lower ? lo : hi;
    if (auto found = at(q)) {
      found->frozen = true;
      return slot = found;
    }
    if (lower) {
      if (--lo < spans[std::size_t(lo_run)].first && --lo_run >= 0) lo = spans[std::size_t(lo_run)].second - 1;
    } else if (++hi >= spans[std::size_t(hi_run)].second && ++hi_run < std::ssize(spans)) {
      hi = spans[std::size_t(hi_run)].first;
    }
  }
  return slot;
}
}  // namespace vecto::core
