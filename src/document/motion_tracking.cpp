#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/tracking_enabled.hpp"
#include "vecto/core/motion_tracking_family.hpp"
#include "vecto/core/copy_on_write.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/image_intent.hpp"
#include <algorithm>
#include <unordered_map>
#include <charconv>
#include <cmath>
#include <limits>
#include <utility>

namespace vecto::core {
double SourceFrameId::seconds() const noexcept { return (double(pts) - double(origin_pts)) * time_base_num / time_base_den; }
double SourceFrameId::end_seconds() const noexcept { return (double(end_pts) - double(origin_pts)) * time_base_num / time_base_den; }
bool operator==(const TrackingSourceIdentity& a, const TrackingSourceIdentity& b) {
  // Relinking one of several shared media instances can renew its asset UUID.
  // A content digest proves identity independently of that document-local handle.
  return (a.digest.empty() ? a.asset == b.asset : true) && a.digest == b.digest && a.interpretation == b.interpretation &&
      a.stream == b.stream && a.time_base_num == b.time_base_num && a.time_base_den == b.time_base_den &&
      a.width == b.width && a.height == b.height && a.orientation == b.orientation &&
      a.aspect_num == b.aspect_num && a.aspect_den == b.aspect_den && a.window == b.window;
}
bool operator==(const PointTrackIntent& a, const PointTrackIntent& b) {
  return a.id == b.id && a.name == b.name && a.enabled == b.enabled && a.locked == b.locked && a.key_smooth == b.key_smooth &&
      a.seed_frame == b.seed_frame && a.seed == b.seed && a.anchors == b.anchors && a.pattern == b.pattern && a.search == b.search &&
      a.attach == b.attach && a.provenance == b.provenance && a.input_revision == b.input_revision && a.automatic == b.automatic && a.cleanup_keys == b.cleanup_keys &&
      (a.surface == b.surface || (a.surface && b.surface && *a.surface == *b.surface)) && (a.samples == b.samples ||
      (a.samples && b.samples && a.samples->encoded == b.samples->encoded && a.samples->diagnostic == b.samples->diagnostic));
}
bool operator==(const MotionTrackerIntent& a, const MotionTrackerIntent& b) {
  return a.owner == b.owner && a.source == b.source && a.algorithm == b.algorithm &&
      same_tracking_frames(a.frames, b.frames) && a.points == b.points && a.masks == b.masks && a.auto_masks == b.auto_masks && a.lens == b.lens &&
      a.solve_settings == b.solve_settings && a.dense == b.dense && (a.solve == b.solve || (a.solve && b.solve && *a.solve == *b.solve)) && a.stale_solve == b.stale_solve && a.layer_3d == b.layer_3d && a.scene == b.scene;
}
// --- Paged track records ---------------------------------------------------------------
const PointTrackIntent& TrackRecords::operator[](std::size_t index) const noexcept {
  const auto page = static_cast<std::size_t>(std::ranges::upper_bound(starts_, index) - starts_.begin()) - 1;
  return (*pages_[page])[index - starts_[page]];
}
std::optional<std::size_t> TrackRecords::index(Uuid id) const noexcept {
  if (ids_)
    if (const auto at = ids_->find(id.handle()); at != ids_->end() && at->second < size_ && (*this)[at->second].id == id) return at->second;
  if (ids_checked_) return std::nullopt;
  // An id changed through write() since the index was derived: scan.
  for (std::size_t page = 0; page < pages_.size(); ++page) {
    const auto& values = *pages_[page];
    for (std::size_t at = 0; at < values.size(); ++at) if (values[at].id == id) return starts_[page] + at;
  }
  return std::nullopt;
}
const PointTrackIntent* TrackRecords::find(Uuid id) const noexcept {
  const auto at = index(id);
  return at ? &(*this)[*at] : nullptr;
}
PointTrackIntent& TrackRecords::write(std::size_t index) {
  const auto page = static_cast<std::size_t>(std::ranges::upper_bound(starts_, index) - starts_.begin()) - 1;
  ids_checked_ = false;
  return detail::detach_shared(pages_[page])[index - starts_[page]];
}
void TrackRecords::write_channels(std::size_t index, Point attach, bool enabled) {
  const auto page = static_cast<std::size_t>(std::ranges::upper_bound(starts_, index) - starts_.begin()) - 1;
  auto& point = detail::detach_shared(pages_[page])[index - starts_[page]];
  point.attach = attach;
  point.enabled = enabled;
}
void TrackRecords::check_ids() {
  if (ids_checked_) return;
  bool current = ids_ && ids_->size() == size_;
  for (std::size_t i = 0; current && i < size_; ++i) {
    const auto at = ids_->find((*this)[i].id.handle());
    current = at != ids_->end() && at->second == i;
  }
  if (!current) reindex();
  ids_checked_ = true;
}
void TrackRecords::push_back(PointTrackIntent value) {
  if (pages_.empty() || pages_.back()->size() >= kPageSize) {
    pages_.push_back(std::make_shared<Page>()); pages_.back()->reserve(kPageSize); starts_.push_back(size_);
  }
  using Ids = std::unordered_map<std::uint32_t, std::size_t>;
  if (!ids_) ids_ = std::make_shared<Ids>();
  else if (ids_.use_count() > 1) ids_ = std::make_shared<Ids>(*ids_); // shared with a copy: extend our own
  ids_->emplace(value.id.handle(), size_);
  detail::detach_shared(pages_.back()).push_back(std::move(value)); ++size_;
}
std::size_t TrackRecords::erase(const std::vector<Uuid>& ids) {
  std::vector<std::uint32_t> handles; handles.reserve(ids.size());
  for (const auto id : ids) handles.push_back(id.handle());
  std::ranges::sort(handles);
  const auto listed = [&](const PointTrackIntent& value) { return std::ranges::binary_search(handles, value.id.handle()); };
  std::size_t removed{};
  for (auto& page : pages_) {
    if (std::ranges::none_of(*page, listed)) continue;
    removed += std::erase_if(detail::detach_shared(page), listed);
  }
  if (removed) { std::erase_if(pages_, [](const auto& page) { return page->empty(); }); reindex(); }
  return removed;
}
void TrackRecords::reindex() {
  starts_.clear(); size_ = 0;
  auto ids = std::make_shared<std::unordered_map<std::uint32_t, std::size_t>>();
  for (const auto& page : pages_) {
    starts_.push_back(size_);
    for (const auto& value : *page) ids->emplace(value.id.handle(), size_++);
  }
  ids_ = std::move(ids);
}
bool operator==(const TrackRecords& a, const TrackRecords& b) {
  if (a.size_ != b.size_) return false;
  if (a.pages_ == b.pages_) return true;
  auto i = a.begin(); auto j = b.begin();
  for (; i != a.end(); ++i, ++j) if (!(*i == *j)) return false;
  return true;
}
// --- Identity and validity -------------------------------------------------------------
SourceImageDomain tracking_image_domain(const ImagePixels& pixels) {
  return {pixels.width, pixels.height, pixels.orientation, pixels.pixel_aspect_num, pixels.pixel_aspect_den,
      {pixels.data_x, pixels.data_y, pixels.full_x, pixels.full_y, pixels.full_width, pixels.full_height}};
}
TrackingSourceIdentity tracking_source_identity(const ImageIntent& image, const ImagePixels& pixels) {
  return tracking_source_identity(image, SourcePlate{pixels.source_frame.value_or(SourceFrameId{}), tracking_image_domain(pixels)});
}
TrackingSourceIdentity tracking_source_identity(const ImageIntent& image, const SourcePlate& plate) {
  const auto& frame = plate.frame; const auto& domain = plate.domain;
  return {image.asset, image.digest, image.interpretation + ":" + image_decode_settings(image),
      frame.stream, frame.time_base_num, frame.time_base_den,
      domain.width, domain.height, domain.orientation, domain.aspect_num, domain.aspect_den, domain.window};
}
TrackingValidity tracking_validity(const MotionTrackerIntent& tracker, const ImageIntent* image) {
  if (!image || !image->video) return TrackingValidity::invalid;
  // Documents open before their footage decoders; that runtime state is not a mismatch.
  if (!image->video_source) return TrackingValidity::pending;
  const auto& source = tracker.source;
  if (const auto domain = image->video_source->analysis_domain())
    if (*domain != SourceImageDomain{source.width, source.height, source.orientation, source.aspect_num, source.aspect_den, source.window})
      return TrackingValidity::invalid;
  // Corrections never invalidate samples (keys): only changed footage content outdates them.
  if (image->digest != source.digest || image->interpretation + ":" + image_decode_settings(*image) != source.interpretation)
    return TrackingValidity::outdated;
  return TrackingValidity::valid;
}
namespace {
bool valid_frame(const SourceFrameId& f) noexcept {
  return f.time_base_num > 0 && f.time_base_den > 0 && f.end_pts > f.pts && f.stream >= 0;
}
bool valid_samples(const TrackingFrameTable* table, const TrackSamples& samples) noexcept {
  if (samples.runs.empty()) return true;
  if (!table) return false;
  std::int64_t end = std::numeric_limits<std::int64_t>::min();
  for (const auto& run : samples.runs) {
    const auto* segment = table->segment(run.segment);
    if (!segment || run.samples.empty() || run.first < segment->first ||
        std::int64_t(run.first) + std::int64_t(run.samples.size()) > segment->end() || run.begin_pts < end) return false;
    const auto& first = segment->frames[static_cast<std::size_t>(run.first - segment->first)];
    const auto& last = segment->frames[static_cast<std::size_t>(run.first - segment->first) + run.samples.size() - 1];
    if (first.pts != run.begin_pts || last.end_pts != run.end_pts) return false;
    end = run.end_pts;
  }
  return true;
}
bool valid_point(const TrackingFrameTable* table, const TrackingSourceIdentity& source, const TrackingLens& lens,
    const PointTrackIntent& point) noexcept {
  const auto extent = [](double pattern, double search) {
    return std::isfinite(pattern) && std::isfinite(search) && pattern >= kTrackingPatternMin && pattern <= kTrackingPatternMax &&
        search >= pattern && search <= kTrackingSearchMax;
  };
  if (point.id.empty() || !std::isfinite(point.seed.x) || !std::isfinite(point.seed.y) || !valid_frame(point.seed_frame) ||
      !extent(point.pattern.x, point.search.x) || !extent(point.pattern.y, point.search.y) ||
      !std::isfinite(point.attach.x) || !std::isfinite(point.attach.y) || std::abs(point.attach.x) > kTrackingAttachLimit ||
      std::abs(point.attach.y) > kTrackingAttachLimit || point.name.size() > 65536 ||
      point.key_smooth < 0 || point.key_smooth > kTrackingKeySmoothMax || !point.input_revision) return false;
  if (point.provenance.size() > kTrackingObservationLimit) return false;
  for (std::size_t i = 0; i < point.provenance.size(); ++i) {
    const auto& p = point.provenance[i];
    if (p.end_pts <= p.begin_pts || (i && point.provenance[i - 1].end_pts > p.begin_pts) ||
        !extent(p.pattern.x, p.search.x) || !extent(p.pattern.y, p.search.y) || p.keys > point.input_revision ||
        p.key_smooth < 0 || p.key_smooth > kTrackingKeySmoothMax || p.blend_key > point.input_revision || p.blend < 0 ||
        p.blend > kTrackingKeySmoothMax || (p.blend == 0) != (p.blend_key == 0)) return false;
  }
  if (point.surface && !valid_surface_settings(*point.surface)) return false;
  double last_anchor = -std::numeric_limits<double>::infinity();
  for (const auto& anchor : point.anchors) {
    if (!valid_frame(anchor.frame) || anchor.frame.seconds() <= last_anchor || !anchor.stamp || anchor.stamp > point.input_revision ||
        !std::isfinite(anchor.position.x) || !std::isfinite(anchor.position.y)) return false;
    // A surface key holds a usable quad (convex, clockwise, near the source frame) and its position
    // is the quad's projective centre (under the tracker's lens); a point key holds no corners.
    if (point.surface) {
      const auto centre = surface_centre(anchor.corners, lens);
      const auto tolerance = 1e-6 * std::max({1., std::abs(centre.x), std::abs(centre.y)});
      if (!surface_quad_usable(anchor.corners, double(source.width), double(source.height), lens) ||
          std::abs(anchor.position.x - centre.x) > tolerance || std::abs(anchor.position.y - centre.y) > tolerance) return false;
    } else if (anchor.corners != std::array<Point, 4>{}) return false;
    last_anchor = anchor.frame.seconds();
  }
  // A surface's samples carry corners and a point's never do.
  if (point.samples && std::ranges::any_of(point.samples->runs, [&](const TrackRun& run) {
        return run.corners.size() != (point.surface ? run.samples.size() : 0); })) return false;
  if (point.anchors.size() > kTrackingObservationLimit) return false;
  return !point.samples || valid_samples(table, *point.samples);
}
} // namespace
bool valid_motion_tracker(const MotionTrackerIntent& tracker, const MotionTrackerIntent* previous) {
  if (tracker.owner.empty() || (!tracker.points.empty() && (!tracker.source.width || !tracker.source.height)) ||
      tracker.source.orientation < 1 || tracker.source.orientation > 8 || tracker.source.stream < 0 ||
      tracker.source.time_base_num <= 0 || tracker.source.time_base_den <= 0 || tracker.source.aspect_num <= 0 ||
      tracker.source.aspect_den <= 0 || tracker.points.size() > kTrackingPointLimit) return false;
  // Analysis inputs: at most kTrackingMaskLimit entries, each shape referenced once; the lens in
  // its limits and invertible over the frame (only its limits before the footage is known).
  if (tracker.masks.size() > kTrackingMaskLimit) return false;
  if (!tracker.layer_3d.empty() && tracker.layer_3d == tracker.owner) return false;
  for (std::size_t i = 0; i < tracker.masks.size(); ++i) {
    const auto& mask = tracker.masks[i];
    if (mask.mode > TrackingMaskMode::include || mask.shape == tracker.owner) return false;
    if (!mask.shape.empty())
      for (std::size_t j = 0; j < i; ++j) if (tracker.masks[j].shape == mask.shape) return false;
  }
  if (tracker.lens.aspect != 1 || tracker.lens.skew != 0) return false; // a footage lens is circular in its source px
  // The camera solve: settings in their limits; a snapshot shared with `previous` is already validated.
  if (!valid_camera_solve_settings(tracker.solve_settings) || !valid_camera_scene_alignment(tracker.scene)) return false;
  if (!valid_dense_cloud_settings(tracker.dense)) return false;
  if (tracking_auto_masks_name(tracker.auto_masks).empty()) return false;
  if (tracker.solve && !(previous && previous->solve == tracker.solve) && !valid_camera_solve(*tracker.solve)) return false;
  if (tracker.lens.known && !tracker.source.width) { if (!valid_tracking_lens({false, tracker.lens.focal, tracker.lens.center,
          tracker.lens.k1, tracker.lens.k2}, 0, 0)) return false; }
  else if (!valid_tracking_lens(tracker.lens, double(tracker.source.width), double(tracker.source.height))) return false;
  const auto* table = tracker.frames.get();
  if (table && (table->stream != tracker.source.stream || table->time_base_num != tracker.source.time_base_num ||
      table->time_base_den != tracker.source.time_base_den)) return false;
  // Pages (and their samples) shared with an already validated value need no revalidation.
  const bool same_table = previous && previous->frames == tracker.frames && previous->lens == tracker.lens;
  std::vector<const void*> trusted;
  if (same_table) for (std::size_t p = 0; p < previous->points.page_count(); ++p) trusted.push_back(previous->points.page_identity(p));
  std::ranges::sort(trusted);
  bool identities_kept = previous && previous->points.size() == tracker.points.size();
  std::size_t at{};
  for (std::size_t p = 0; p < tracker.points.page_count(); ++p) {
    const auto size = tracker.points.page_size(p);
    if (std::ranges::binary_search(trusted, tracker.points.page_identity(p))) { at += size; continue; }
    for (std::size_t i = 0; i < size; ++i, ++at) {
      const auto& point = tracker.points[at];
      if (!valid_point(table, tracker.source, tracker.lens, point)) return false;
      if (identities_kept && previous->points[at].id != point.id) identities_kept = false;
    }
  }
  if (identities_kept) return true;
  std::vector<std::uint32_t> ids; ids.reserve(tracker.points.size());
  for (const auto& point : tracker.points) ids.push_back(point.id.handle());
  std::ranges::sort(ids);
  return std::ranges::adjacent_find(ids) == ids.end();
}
// --- Sampling ---------------------------------------------------------------------------
std::vector<TrackObservation> tracking_observations(const MotionTrackerIntent& tracker, const PointTrackIntent& point,
    std::vector<TrackCorners>* corners) {
  if (corners) corners->clear();
  if (!point.samples || !tracker.frames) return {};
  return tracking_observations(*tracker.frames, *point.samples, corners);
}
namespace {
std::optional<TrackObservation> observation(const TrackingFrameTable& table, const TrackSamples& samples, const TrackSample& sample,
    TrackingFrameRef ref, TrackCorners* corners) {
  const auto frame = table.frame(ref);
  if (!frame) return std::nullopt;
  TrackObservation result{*frame, sample.position(), sample.quality(), sample.error(), sample.valid(), sample.backward()};
  if (corners)
    if (const auto quad = tracking_corners_at(samples, ref, frame->pts)) *corners = *quad;
  return result;
}
} // namespace
std::optional<TrackObservation> tracking_sample(const MotionTrackerIntent& tracker, const PointTrackIntent& point, double seconds,
    const TrackingEnabledTimes* enabled, TrackCorners* corners) {
  if (!point.samples || !tracker.frames) return std::nullopt;
  const auto ref = tracker.frames->at_time(seconds);
  const auto* sample = ref ? tracking_sample_at(*point.samples, *ref) : nullptr;
  if (!sample || !sample->valid()) return std::nullopt;
  TrackCorners quad{};
  auto result = observation(*tracker.frames, *point.samples, *sample, *ref, &quad);
  if (result && tracking_excluded(point, enabled, result->frame)) return std::nullopt;
  if (result && corners && point.surface) *corners = quad;
  return result;
}
std::optional<TrackObservation> tracking_marker_sample(const MotionTrackerIntent& tracker, const PointTrackIntent& point, double seconds,
    TrackCorners* corners) {
  if (!point.samples || !tracker.frames) return std::nullopt;
  const auto& table = *tracker.frames;
  const auto ref = table.at_time(seconds);
  // Without a table frame, the time's position among frames still orders it against runs.
  const auto pts = ref ? table.frame(*ref)->pts :
      static_cast<std::int64_t>(std::floor(seconds * table.time_base_den / table.time_base_num + 1e-7)) + table.origin_pts;
  const auto marker = tracking_marker_at(*point.samples, ref, pts);
  return marker ? observation(table, *point.samples, *marker->sample, marker->frame, corners) : std::nullopt;
}
const TrackingProvenance* tracking_provenance_at(const PointTrackIntent& point, std::int64_t pts) noexcept {
  const auto at = std::ranges::upper_bound(point.provenance, pts, {}, &TrackingProvenance::begin_pts);
  if (at == point.provenance.begin() || pts >= std::prev(at)->end_pts) return nullptr;
  return &*std::prev(at);
}
bool tracking_key_off_path(const TrackingProvenance& produced, std::int64_t key, bool backward) noexcept {
  // The recorded frames, never the span's bounds (a later split or re-run moves those).
  if (!produced.reacquired) return false;
  return backward ? key > produced.reacquired_pts && key < produced.reference_pts :
      key > produced.reference_pts && key < produced.reacquired_pts;
}
bool tracking_may_be_older(const PointTrackIntent& point, const TrackingAnalysisInputs* inputs) noexcept {
  if (point.anchors.empty() || point.provenance.empty()) return false;
  const auto key = std::ranges::max(point.anchors, {}, &TrackingAnchor::stamp).stamp;
  return std::ranges::any_of(point.provenance, [&](const TrackingProvenance& p) {
    return p.keys < key || (inputs && (p.masks != inputs->masks || p.lens != inputs->lens));
  });
}
bool tracking_older(const PointTrackIntent& point, const TrackObservation& sample, const TrackingEnabledTimes* enabled,
    const TrackingAnalysisInputs* inputs) noexcept {
  return tracking_older_reason(point, sample, enabled, inputs) != TrackingOlder::none;
}
TrackingOlder tracking_older_reason(const PointTrackIntent& point, const TrackObservation& sample, const TrackingEnabledTimes* enabled,
    const TrackingAnalysisInputs* inputs) noexcept {
  if (!sample.valid || sample.excluded || tracking_excluded(point, enabled, sample.frame)) return TrackingOlder::none;
  const auto pts = sample.frame.pts;
  const auto* produced = tracking_provenance_at(point, pts);
  if (!produced) return TrackingOlder::none;
  if (inputs && (produced->masks != inputs->masks || produced->lens != inputs->lens)) {
    // A key's own frame holds its authored position, whatever the analysis inputs.
    const auto key = std::ranges::lower_bound(point.anchors, pts, {}, [](const TrackingAnchor& a) { return a.frame.pts; });
    if (key == point.anchors.end() || key->frame.pts != pts)
      return produced->masks != inputs->masks ? TrackingOlder::masks : TrackingOlder::lens;
  }
  // The key on the sample's path: forward samples follow the nearest key at or before them,
  // backward samples the nearest key at or after them, skipping a key inside a gap their span
  // jumped over. A key on a frame where Enabled is off makes nothing older: no run starts there
  // (Retrack has no interval for it), and runs from earlier keys stop at it.
  const auto off_path = [&](std::int64_t key) { return tracking_key_off_path(*produced, key, sample.backward); };
  const auto newer = [&](const TrackingAnchor& key) { return produced->keys < key.stamp && !tracking_excluded(point, enabled, key.frame); };
  const auto key_pts = [](const TrackingAnchor& a) { return a.frame.pts; };
  if (sample.backward) {
    for (auto at = std::ranges::lower_bound(point.anchors, pts, {}, key_pts); at != point.anchors.end(); ++at)
      if (!off_path(at->frame.pts)) return newer(*at) ? TrackingOlder::key : TrackingOlder::none;
  } else {
    for (auto at = std::ranges::upper_bound(point.anchors, pts, {}, key_pts); at != point.anchors.begin();)
      if (--at; !off_path(at->frame.pts)) return newer(*at) ? TrackingOlder::key : TrackingOlder::none;
  }
  return TrackingOlder::none;
}
std::size_t tracking_older_count(const MotionTrackerIntent& tracker, const PointTrackIntent& point, const TrackingEnabledTimes* enabled,
    const TrackingAnalysisInputs* inputs) {
  if (!point.samples || !tracker.frames || !tracking_may_be_older(point, inputs)) return 0;
  return tracking_track_facts(tracker, point, enabled, inputs).older;
}
namespace {
std::string next_track_name(const TrackRecords& records, std::string_view prefix) {
  std::vector<std::uint64_t> used;
  for (const auto& point : records) {
    if (!point.name.starts_with(prefix)) continue;
    std::uint64_t n{};
    const auto* begin = point.name.data() + prefix.size(); const auto* end = point.name.data() + point.name.size();
    if (const auto [at, error] = std::from_chars(begin, end, n); error == std::errc{} && at == end && n) used.push_back(n);
  }
  std::ranges::sort(used);
  std::uint64_t next = 1;
  for (const auto n : used) { if (n == next) ++next; else if (n > next) break; }
  return std::string(prefix) + std::to_string(next);
}
} // namespace
std::string next_tracking_point_name(const TrackRecords& records) { return next_track_name(records, "Point "); }
std::string next_tracking_surface_name(const TrackRecords& records) { return next_track_name(records, "Surface "); }
// --- Family -----------------------------------------------------------------------------
const std::vector<MotionTrackerIntent>& MotionTrackingFamily::all() const noexcept { return document_.motion_trackers_; }
const MotionTrackerIntent* MotionTrackingFamily::find(Uuid owner) const noexcept {
  const auto& values = all();
  const auto at = std::ranges::find(values, owner, &MotionTrackerIntent::owner);
  return at == values.end() ? nullptr : &*at;
}
const MotionTrackerIntent* MotionTrackingFamily::for_footage(Uuid footage) const noexcept {
  const auto& values = all();
  const auto at = std::ranges::find_if(values, [&](const auto& value) { return document_.parent_of(value.owner) == footage; });
  return at == values.end() ? nullptr : &*at;
}
Uuid MotionTrackingFamily::footage(Uuid owner) const noexcept {
  const auto parent = document_.parent_of(owner);
  const auto* image = parent ? document_.raster.find_image(*parent) : nullptr;
  return image && image->video ? *parent : Uuid{};
}
bool MotionTrackingFamily::set(MotionTrackerIntent value) {
  const auto* group = document_.find_group(value.owner);
  const auto& current = std::as_const(document_.motion_trackers_).values();
  const auto at = std::ranges::find(current, value.owner, &MotionTrackerIntent::owner);
  value.points.check_ids(); // ids renewed through write() (copies) are indexed again
  if (!group || group->layout || group->filter_layer || group->recording || group->perspective || group->pattern ||
      group->editorial || group->composition || group->camera || group->alembic || group->alembic_proxy ||
      group->drawing_sheet || group->bone || document_.layers_3d.find(value.owner) ||
      !valid_motion_tracker(value, at == current.end() ? nullptr : &*at)) return false;
  const auto owner = value.owner;
  if (at != current.end() && *at == value) return true;
  if (at == current.end()) document_.motion_trackers_.push_back(std::move(value));
  else document_.motion_trackers_[static_cast<std::size_t>(at - current.begin())] = std::move(value);
  // Tracking data draws only as the canvas overlay (read live): cached rendered frames stay valid.
  document_.mark_unrendered_changed({owner});
  return true;
}
namespace {
// A track's animated channel values.
struct Channels final {
  Point attach; bool enabled{};
  friend bool operator==(const Channels&, const Channels&) = default;
};
// Applies one channel value; false when it is refused.
bool apply_channel(Channels& channels, TrackingChannel channel, double value) noexcept {
  if (!std::isfinite(value)) return false;
  if (channel == TrackingChannel::enabled) { channels.enabled = value != 0; return true; }
  if (std::abs(value) > kTrackingAttachLimit) return false;
  (channel == TrackingChannel::attach_y ? channels.attach.y : channels.attach.x) = value;
  return true;
}
} // namespace
bool MotionTrackingFamily::set_channel(Uuid owner, Uuid track, TrackingChannel channel, double value) {
  const auto& current = std::as_const(document_.motion_trackers_).values();
  const auto at = std::ranges::find(current, owner, &MotionTrackerIntent::owner);
  if (at == current.end()) return false;
  const auto index = at->points.index(track);
  if (!index) return false;
  const auto& stored = at->points[*index];
  Channels edited{stored.attach, stored.enabled};
  if (!apply_channel(edited, channel, value)) return false;
  if (edited == Channels{stored.attach, stored.enabled}) return true;
  auto& tracker = document_.motion_trackers_[static_cast<std::size_t>(at - current.begin())];
  tracker.points.write_channels(*index, edited.attach, edited.enabled);
  document_.mark_unrendered_changed({owner});
  return true;
}
std::size_t MotionTrackingFamily::set_channels(Uuid owner, std::span<const TrackingChannelValue> values) {
  const auto& current = std::as_const(document_.motion_trackers_).values();
  const auto at = std::ranges::find(current, owner, &MotionTrackerIntent::owner);
  if (at == current.end()) return 0;
  // One walk over the records resolves every keyed track (a lookup per value would scan them).
  std::unordered_map<Uuid, std::vector<std::size_t>> wanted;
  for (std::size_t i = 0; i < values.size(); ++i)
    if (std::isfinite(values[i].value) && (values[i].channel == TrackingChannel::enabled || std::abs(values[i].value) <= kTrackingAttachLimit))
      wanted[values[i].track].push_back(i);
  std::vector<std::pair<std::size_t, Channels>> changes; // record index, its new channel values
  std::size_t applied{}, index{};
  for (auto record = at->points.begin(); record != at->points.end() && !wanted.empty(); ++record, ++index) {
    const auto found = wanted.find(record->id);
    if (found == wanted.end()) continue;
    Channels edited{record->attach, record->enabled};
    for (const auto i : found->second) applied += apply_channel(edited, values[i].channel, values[i].value);
    if (edited != Channels{record->attach, record->enabled}) changes.emplace_back(index, edited);
    wanted.erase(found);
  }
  if (changes.empty()) return applied;
  auto& tracker = document_.motion_trackers_[static_cast<std::size_t>(at - current.begin())];
  for (const auto& [record, value] : changes) tracker.points.write_channels(record, value.attach, value.enabled);
  document_.mark_unrendered_changed({owner});
  return applied;
}
void MotionTrackingFamily::erase_owners(const std::vector<Uuid>& ids) {
  document_.motion_trackers_.erase_if([&](const auto& value) { return std::ranges::find(ids, value.owner) != ids.end(); });
}
} // namespace vecto::core
