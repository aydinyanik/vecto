// The error inspector's derived data of a camera solve (TRACK-004 T4c; spec 11.5).
#include "vecto/core/camera_solve_errors.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/tracking_enabled.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace vecto::core {
std::span<const SolveErrorEntry> SolveErrors::on(std::size_t camera) const noexcept {
  if (camera >= frames.size()) return {};
  return std::span<const SolveErrorEntry>(entries).subspan(frames[camera].first, frames[camera].count);
}

std::shared_ptr<const SolveErrors> make_solve_errors(std::shared_ptr<const CameraSolve> solve) {
  if (!solve) return nullptr;
  auto errors = std::make_shared<SolveErrors>();
  const auto cameras = solve->cameras.size();
  errors->frames.resize(cameras);
  // Counting sort by camera, then each camera's entries by error (worst first).
  std::vector<std::uint32_t> counts(cameras + 1, 0);
  errors->record_first.assign(solve->tracks.size() + 1, 0);
  for (std::size_t t = 0; t < solve->tracks.size(); ++t) {
    errors->record_first[t + 1] = errors->record_first[t] + std::uint32_t(solve->tracks[t].observations.size());
    for (const auto& o : solve->tracks[t].observations) if (o.camera < cameras) ++counts[o.camera + 1];
  }
  for (std::size_t c = 0; c < cameras; ++c) counts[c + 1] += counts[c];
  errors->entries.resize(counts[cameras]);
  errors->entry_of.assign(errors->record_first.back(), std::numeric_limits<std::uint32_t>::max());
  auto next = counts;
  for (std::uint32_t t = 0; t < solve->tracks.size(); ++t) {
    const auto& observations = solve->tracks[t].observations;
    for (std::uint32_t i = 0; i < observations.size(); ++i) {
      const auto& o = observations[i];
      if (o.camera < cameras) errors->entries[next[o.camera]++] = {t, i, o.error, o.inlier};
    }
  }
  // Each camera's slot in the solved range: its frames are the cameras and the unsolved frames (by PTS).
  std::size_t unsolved{};
  for (std::size_t c = 0; c < cameras; ++c) {
    while (unsolved < solve->unsolved.size() && solve->unsolved[unsolved] < solve->cameras[c].pts) ++unsolved;
    errors->frames[c].slot = std::uint32_t(c + unsolved);
  }
  errors->range_frames = std::uint32_t(cameras + solve->unsolved.size());
  for (std::size_t c = 0; c < cameras; ++c) {
    auto& frame = errors->frames[c];
    frame.first = counts[c]; frame.count = counts[c + 1] - counts[c];
    frame.rms = solve->cameras[c].error;
    const auto begin = errors->entries.begin() + frame.first, end = begin + frame.count;
    std::sort(begin, end, [](const SolveErrorEntry& a, const SolveErrorEntry& b) {
      return a.error != b.error ? a.error > b.error : a.record < b.record;
    });
    for (auto at = begin; at != end; ++at) {
      if (at->inlier) { ++frame.inliers; frame.worst = std::max(frame.worst, at->error); }
      else ++frame.outliers;
      errors->entry_of[errors->record_first[at->record] + at->observation] = std::uint32_t(at - errors->entries.begin());
    }
    errors->weak += frame.inliers < kCameraSolveFrameInliers;
    errors->peak_rms = std::max(errors->peak_rms, frame.rms);
    errors->peak_worst = std::max(errors->peak_worst, frame.worst);
  }
  errors->warning = float(camera_solve_warning_error(*solve));
  errors->high = float(camera_solve_high_error(*solve));
  errors->solve = std::move(solve);
  return errors;
}

std::vector<Uuid> solve_frame_worst_tracks(const SolveErrors& errors, std::size_t camera, std::size_t limit) {
  std::vector<Uuid> tracks;
  if (!errors.solve) return tracks;
  const auto entries = errors.on(camera);
  // The inliers above a threshold, worst first (the entries are sorted by error; outliers never count: the solve
  // already ignores them, so they do not make the spike).
  const auto above = [&](float threshold) {
    for (const auto& entry : entries) {
      if (!(entry.error > threshold) || tracks.size() >= limit) break;
      if (entry.inlier) tracks.push_back(errors.solve->tracks[entry.record].track);
    }
  };
  above(errors.high);
  if (tracks.empty()) above(errors.warning);
  if (tracks.empty())
    if (const auto at = std::ranges::find_if(entries, [](const SolveErrorEntry& e) { return e.inlier; }); at != entries.end())
      tracks.push_back(errors.solve->tracks[at->record].track);
  return tracks;
}

const SolvedTrack* solve_errors_track(const SolveErrors& errors, Uuid track) noexcept {
  return errors.solve ? solved_track(*errors.solve, track) : nullptr;
}

std::shared_ptr<const SolveResiduals> make_solve_residuals(std::shared_ptr<const SolveErrors> errors, const MotionTrackerIntent& tracker) {
  if (!errors || !errors->solve) return nullptr;
  const auto& solve = *errors->solve;
  auto residuals = std::make_shared<SolveResiduals>();
  residuals->width = tracker.source.width; residuals->height = tracker.source.height;
  residuals->tracked.resize(errors->entries.size());
  // Each camera's source frame in the tracker's table (the disabled check reads Enabled there).
  residuals->frames.resize(solve.cameras.size());
  std::unordered_map<std::int64_t, std::size_t> camera_of_pts;
  camera_of_pts.reserve(solve.cameras.size());
  for (std::size_t c = 0; c < solve.cameras.size(); ++c) camera_of_pts.emplace(solve.cameras[c].pts, c);
  if (tracker.frames)
    for (const auto& segment : tracker.frames->segments)
      for (std::size_t i = 0; i < segment->frames.size(); ++i)
        if (const auto at = camera_of_pts.find(segment->frames[i].pts); at != camera_of_pts.end())
          residuals->frames[at->second] = tracker.frames->frame(*segment, segment->first + std::int32_t(i));
  // The observed positions the solve read (the residual equals its curve point; edits since are marks).
  for (std::size_t e = 0; e < errors->entries.size(); ++e) {
    const auto& entry = errors->entries[e];
    residuals->tracked[e] = solve.tracks[entry.record].observations[entry.observation].observed;
  }
  // Heat: mean inlier error per plate cell over the solved range.
  const auto w = residuals->width, h = residuals->height;
  if (w && h) {
    residuals->cell = float(std::min(w, h)) / float(kSolveHeatCells);
    residuals->columns = std::uint32_t(std::ceil(float(w) / residuals->cell));
    residuals->rows = std::uint32_t(std::ceil(float(h) / residuals->cell));
    const auto cells = std::size_t(residuals->columns) * residuals->rows;
    std::vector<double> sum(cells, 0);
    residuals->heat_count.assign(cells, 0);
    for (std::size_t e = 0; e < errors->entries.size(); ++e) {
      const auto& p = residuals->tracked[e];
      if (!errors->entries[e].inlier || !std::isfinite(p[0]) || !std::isfinite(p[1])) continue;
      const auto x = static_cast<std::size_t>(std::clamp(
          std::floor(static_cast<double>(p[0]) / residuals->cell),
          0.0, static_cast<double>(residuals->columns - 1)));
      const auto y = static_cast<std::size_t>(std::clamp(
          std::floor(static_cast<double>(p[1]) / residuals->cell),
          0.0, static_cast<double>(residuals->rows - 1)));
      const auto cell = std::size_t(y) * residuals->columns + std::size_t(x);
      sum[cell] += errors->entries[e].error; ++residuals->heat_count[cell];
    }
    residuals->heat.resize(cells);
    for (std::size_t c = 0; c < cells; ++c) {
      residuals->heat[c] = residuals->heat_count[c] ? float(sum[c] / residuals->heat_count[c]) : std::numeric_limits<float>::quiet_NaN();
      if (residuals->heat_count[c]) residuals->heat_peak = std::max(residuals->heat_peak, residuals->heat[c]);
    }
  }
  residuals->errors = std::move(errors);
  return residuals;
}

std::span<const std::uint32_t> SolveResidualMarks::on(std::size_t camera) const noexcept {
  if (camera + 1 >= offsets.size()) return {};
  return std::span<const std::uint32_t>(entries).subspan(offsets[camera], offsets[camera + 1] - offsets[camera]);
}
bool SolveResidualMarks::contains(std::size_t camera, std::uint32_t entry) const noexcept {
  return std::ranges::binary_search(on(camera), entry);
}

SolveResidualMarks solve_residuals_disabled(const SolveResiduals& residuals, const MotionTrackerIntent& tracker, const TrackingExclusion* exclusion) {
  SolveResidualMarks disabled;
  const auto& errors = *residuals.errors;
  const auto& solve = *errors.solve;
  // Per record: its current track (null: deleted since the solve) and its keyed Enabled.
  std::vector<const PointTrackIntent*> points(solve.tracks.size());
  std::vector<const TrackingEnabledTimes*> times(solve.tracks.size());
  for (std::size_t t = 0; t < solve.tracks.size(); ++t) {
    if (solve.tracks[t].observations.empty()) continue;
    points[t] = tracker.points.find(solve.tracks[t].track);
    times[t] = points[t] && exclusion ? exclusion->times(points[t]->id) : nullptr;
  }
  disabled.offsets.assign(errors.frames.size() + 1, 0);
  for (std::size_t c = 0; c < errors.frames.size(); ++c) {
    const auto& frame = errors.frames[c];
    const auto& id = c < residuals.frames.size() ? residuals.frames[c] : std::nullopt;
    for (std::uint32_t e = frame.first; e < frame.first + frame.count; ++e) {
      const auto* point = points[errors.entries[e].record];
      if (!point || (id && tracking_excluded(*point, times[errors.entries[e].record], *id))) disabled.entries.push_back(e);
    }
    disabled.offsets[c + 1] = std::uint32_t(disabled.entries.size());
  }
  return disabled;
}

std::vector<std::uint32_t> solve_record_edited(const SolveErrors& errors, std::uint32_t record, const TrackingFrameTable& frames, const PointTrackIntent& point) {
  std::vector<std::uint32_t> edited;
  const auto& solve = *errors.solve;
  if (record >= solve.tracks.size()) return edited;
  const auto& observations = solve.tracks[record].observations;
  if (observations.empty()) return edited;
  const auto observed = point.samples && !point.is_surface() ? tracking_observations(frames, *point.samples) : std::vector<TrackObservation>{};
  for (std::uint32_t i = 0; i < observations.size(); ++i) {
    const auto& o = observations[i];
    if (o.camera >= solve.cameras.size()) continue;
    const auto pts = solve.cameras[o.camera].pts;
    const auto at = std::ranges::lower_bound(observed, pts, {}, [](const TrackObservation& t) { return t.frame.pts; });
    const bool same = at != observed.end() && at->frame.pts == pts && at->valid &&
        std::hypot(at->position.x - double(o.observed[0]), at->position.y - double(o.observed[1])) <= double(kSolveEditedPx);
    if (!same) edited.push_back(i);
  }
  return edited;
}

SolveResidualMarks solve_residual_marks(const SolveErrors& errors, std::span<const std::vector<std::uint32_t>> by_record) {
  SolveResidualMarks marks;
  for (std::uint32_t r = 0; r < by_record.size() && r + 1 < errors.record_first.size(); ++r)
    for (const auto i : by_record[r])
      if (errors.record_first[r] + i < errors.record_first[r + 1])
        if (const auto e = errors.entry(r, i); e < errors.entries.size()) marks.entries.push_back(e);
  // Entries are laid out camera by camera: sorted, they are grouped by camera.
  std::ranges::sort(marks.entries);
  marks.offsets.assign(errors.frames.size() + 1, 0);
  std::size_t at{};
  for (std::size_t c = 0; c < errors.frames.size(); ++c) {
    const auto end = errors.frames[c].first + errors.frames[c].count;
    while (at < marks.entries.size() && marks.entries[at] < end) ++at;
    marks.offsets[c + 1] = std::uint32_t(at);
  }
  return marks;
}

std::size_t solve_errors_bytes(const SolveErrors& errors) noexcept {
  return sizeof(SolveErrors) + errors.frames.capacity() * sizeof(SolveFrameErrors) + errors.entries.capacity() * sizeof(SolveErrorEntry) +
         (errors.record_first.capacity() + errors.entry_of.capacity()) * sizeof(std::uint32_t);
}
std::size_t solve_residuals_bytes(const SolveResiduals& residuals) noexcept {
  return sizeof(SolveResiduals) + residuals.tracked.capacity() * sizeof(std::array<float, 2>) +
         residuals.frames.capacity() * sizeof(std::optional<SourceFrameId>) + residuals.heat.capacity() * sizeof(float) +
         residuals.heat_count.capacity() * sizeof(std::uint32_t);
}
std::size_t solve_residual_marks_bytes(const SolveResidualMarks& marks) noexcept {
  return sizeof(SolveResidualMarks) + (marks.offsets.capacity() + marks.entries.capacity()) * sizeof(std::uint32_t);
}
} // namespace vecto::core
