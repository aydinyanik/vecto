// The camera solve's error inspector data and residual overlay in the UI (TRACK-004 T4c; spec 11.5).
#include "tracking_solve_residuals.hpp"
#include "attribute_tooltips.hpp"
#include "tracking_canvas.hpp"
#include "tracking_point_cloud.hpp"
#include "../../renderer/skia_solve_cloud_overlay.hpp"
#include "../../renderer/skia_solve_residual_overlay.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/tracking_enabled.hpp"
#include <QtGui/QKeySequence>
#include <QtWidgets/QMenu>
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace vecto::ui::windows {
namespace {
template <class T, class U> bool same(const std::weak_ptr<T>& a, const std::shared_ptr<U>& b) { return !a.owner_before(b) && !b.owner_before(a); }
template <class T, class U> bool same(const std::weak_ptr<T>& a, const std::weak_ptr<U>& b) { return !a.owner_before(b) && !b.owner_before(a); }
// The last two snapshots' errors (the inspector panel and the canvas share them), with the document and tracker
// they were shown for (a closed document or a deleted tracker drops them).
struct ErrorsEntry final { core::Uuid document, tracker; std::shared_ptr<const core::SolveErrors> errors; };
thread_local std::array<ErrorsEntry, 2> errors_cache;
// The last two snapshots' residuals (keyed by the errors and the frame table; they depend on nothing else) and
// their marks: disabled (the keyed Enabled and each track's base Enabled) and edited (each track's samples). The
// marks follow the tracker through its record pages: an unchanged page holds unchanged tracks, so a frame with
// no edit costs one handle comparison per page, and an edit re-reads only the tracks of the page it wrote.
struct ResidualsEntry final {
  core::Uuid document, tracker;
  std::shared_ptr<const core::SolveErrors> errors;
  std::weak_ptr<const core::TrackingFrameTable> frames;
  std::shared_ptr<const core::SolveResiduals> residuals;
  std::weak_ptr<const void> ids;                                // the tracker's id index the page map is for
  std::vector<std::weak_ptr<const void>> pages;                 // per record page: the handle the marks reflect
  std::vector<std::vector<std::uint32_t>> records_of_page;      // per record page: its solve records
  std::vector<std::weak_ptr<const core::TrackSamples>> samples; // per solve record (empty: no track)
  std::vector<std::uint8_t> enabled;                            // per solve record: 0 gone, 1 on, 2 off
  std::vector<std::vector<std::uint32_t>> edited_by_record;
  std::weak_ptr<const core::TrackingExclusion> exclusion;
  bool exclusion_known{};
  std::shared_ptr<const core::SolveResidualMarks> disabled, edited;
  std::shared_ptr<const renderer::SolveResidualBuffer> buffer;
};
thread_local std::array<ResidualsEntry, 2> residuals_cache;

// Drops what belongs to a closed document or to a tracker that is gone (review m12).
void prune(core::EditorServices& editor) {
  const bool open = editor.session.document_open();
  const auto& document = editor.session.document();
  const auto stale = [&](core::Uuid owner, core::Uuid tracker) {
    return !open || owner != document.id() || !document.motion_tracking.find(tracker);
  };
  for (auto& entry : errors_cache) if (entry.errors && stale(entry.document, entry.tracker)) entry = {};
  for (auto& entry : residuals_cache) if (entry.errors && stale(entry.document, entry.tracker)) entry = {};
}
std::shared_ptr<const core::SolveErrors> errors_for(core::EditorServices& editor, core::Uuid tracker, const std::shared_ptr<const core::CameraSolve>& solve) {
  if (!solve) return nullptr;
  for (const auto& entry : errors_cache) if (entry.errors && entry.errors->solve == solve) return entry.errors;
  auto errors = core::make_solve_errors(solve);
  errors_cache[1] = std::move(errors_cache[0]); errors_cache[0] = {editor.session.document().id(), tracker, errors};
  return errors;
}
// Brings the entry's marks up to date with the tracker; true when they changed.
bool update_marks(core::EditorServices& editor, ResidualsEntry& entry, const core::MotionTrackerIntent& tracker) {
  const auto& solve = *entry.errors->solve;
  const auto& points = tracker.points;
  const auto records = solve.tracks.size();
  bool remap = !same(entry.ids, points.id_index()) || entry.pages.size() != points.page_count();
  if (remap) {
    // Which page holds each solve record's track (by the id index; a deleted track belongs to no page).
    std::vector<std::size_t> starts(points.page_count() + 1, 0);
    for (std::size_t p = 0; p < points.page_count(); ++p) starts[p + 1] = starts[p] + points.page_size(p);
    entry.records_of_page.assign(points.page_count(), {});
    for (std::uint32_t r = 0; r < records; ++r)
      if (const auto index = points.index(solve.tracks[r].track); index && !solve.tracks[r].observations.empty())
        entry.records_of_page[std::size_t(std::ranges::upper_bound(starts, *index) - starts.begin() - 1)].push_back(r);
    entry.ids = points.id_index();
    entry.pages.assign(points.page_count(), {});
    entry.samples.assign(records, {}); entry.enabled.assign(records, 0);
    entry.edited_by_record.assign(records, {});
  }
  bool disabled_dirty = remap || !entry.disabled, edited_dirty = remap || !entry.edited;
  for (std::size_t p = 0; p < points.page_count(); ++p) {
    const auto handle = points.page_handle(p);
    if (!remap && same(entry.pages[p], handle)) continue;
    entry.pages[p] = handle;
    for (const auto r : entry.records_of_page[p]) {
      const auto* point = points.find(solve.tracks[r].track);
      const std::uint8_t on = point ? (point->enabled ? 1 : 2) : 0;
      if (on != entry.enabled[r]) { entry.enabled[r] = on; disabled_dirty = true; }
      const std::weak_ptr<const core::TrackSamples> samples = point ? point->samples : nullptr;
      if (!remap && same(entry.samples[r], samples)) continue;
      entry.samples[r] = samples;
      auto edited = point && tracker.frames ? core::solve_record_edited(*entry.errors, r, *tracker.frames, *point) : std::vector<std::uint32_t>{};
      if (edited != entry.edited_by_record[r]) { entry.edited_by_record[r] = std::move(edited); edited_dirty = true; }
    }
  }
  const auto exclusion = editor.tracking.exclusion(entry.tracker);
  if (!entry.exclusion_known || !same(entry.exclusion, exclusion)) { entry.exclusion = exclusion; entry.exclusion_known = true; disabled_dirty = true; }
  bool changed = false;
  if (disabled_dirty) {
    auto disabled = core::solve_residuals_disabled(*entry.residuals, tracker, exclusion.get());
    if (!entry.disabled || *entry.disabled != disabled) { entry.disabled = std::make_shared<const core::SolveResidualMarks>(std::move(disabled)); changed = true; }
  }
  if (edited_dirty) {
    auto edited = core::solve_residual_marks(*entry.errors, entry.edited_by_record);
    if (!entry.edited || *entry.edited != edited) { entry.edited = std::make_shared<const core::SolveResidualMarks>(std::move(edited)); changed = true; }
  }
  return changed;
}
ResidualsEntry* residuals_for(core::EditorServices& editor, core::Uuid tracker_id) {
  prune(editor);
  const auto* tracker = editor.session.document().motion_tracking.find(tracker_id);
  if (!tracker || !tracker->solve) return nullptr;
  const auto errors = errors_for(editor, tracker_id, tracker->solve);
  auto at = std::ranges::find_if(residuals_cache, [&](const ResidualsEntry& entry) { return entry.errors == errors && same(entry.frames, tracker->frames); });
  if (at == residuals_cache.end()) {
    residuals_cache[1] = std::move(residuals_cache[0]);
    residuals_cache[0] = {};
    auto& entry = residuals_cache[0];
    entry.document = editor.session.document().id(); entry.tracker = tracker_id;
    entry.errors = errors; entry.frames = tracker->frames; entry.residuals = core::make_solve_residuals(errors, *tracker);
    at = residuals_cache.begin();
  }
  auto& entry = *at;
  if (!entry.residuals) return nullptr;
  const auto previous = entry.buffer; // its line vertices are reused when only the marks change
  if (update_marks(editor, entry, *tracker) || !entry.buffer)
    entry.buffer = std::make_shared<const renderer::SolveResidualBuffer>(entry.residuals, entry.disabled, entry.edited, previous.get());
  return &entry;
}
// Whether `p` lies inside the convex plate quad (device px).
bool inside_plate(const std::optional<std::array<core::Point, 4>>& plate, core::Point p) {
  if (!plate) return true;
  int sign = 0;
  for (std::size_t i = 0; i < 4; ++i) {
    const auto& a = (*plate)[i]; const auto& b = (*plate)[(i + 1) % 4];
    const double cross = (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
    const int s = cross > 0 ? 1 : cross < 0 ? -1 : 0;
    if (s && sign && s != sign) return false;
    if (s) sign = s;
  }
  return true;
}
double segment_distance(core::Point p, core::Point a, core::Point b) {
  const double dx = b.x - a.x, dy = b.y - a.y, length = dx * dx + dy * dy;
  const double t = length > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / length, 0., 1.) : 0.;
  return std::hypot(p.x - (a.x + t * dx), p.y - (a.y + t * dy));
}
} // namespace

std::shared_ptr<const core::SolveErrors> tracking_solve_errors(core::EditorServices& editor, core::Uuid tracker_id) {
  prune(editor);
  const auto* tracker = editor.session.document().motion_tracking.find(tracker_id);
  return tracker ? errors_for(editor, tracker_id, tracker->solve) : nullptr;
}
TrackingSolveResiduals tracking_solve_residuals(core::EditorServices& editor, core::Uuid tracker) {
  const auto* entry = residuals_for(editor, tracker);
  return entry ? TrackingSolveResiduals{entry->residuals, entry->disabled, entry->edited, entry->buffer && entry->buffer->refused()} : TrackingSolveResiduals{};
}
void release_tracking_solve_caches(core::EditorServices& editor) { prune(editor); }

std::optional<TrackingResidualFrame> tracking_residual_overlay(core::EditorServices& editor, const TrackingCanvasMarkers& markers,
                                                               const core::CanvasProjection& projection) {
  if (!editor.tracking.show_residuals && !editor.tracking.show_residual_heat) return std::nullopt;
  const auto* camera = tracking_displayed_camera(editor, markers);
  if (!camera) return std::nullopt;
  const auto* entry = residuals_for(editor, markers.tracker);
  if (!entry || !entry->buffer) return std::nullopt;
  const auto& solve = *entry->errors->solve;
  const auto* own = core::solved_camera_at(solve, camera->pts);
  if (!own) return std::nullopt;
  auto view = tracking_solve_view(markers, projection, solve, *own);
  if (!view) return std::nullopt;
  TrackingResidualFrame frame{entry->buffer, {}};
  frame.view.camera = std::move(*view);
  frame.view.frame = std::uint32_t(own - solve.cameras.data());
  frame.view.lines = editor.tracking.show_residuals; frame.view.heat = editor.tracking.show_residual_heat;
  // Zoomed out, the lines keep a screen-space length floor (legible styles at fit-to-view): the plate's mean scale,
  // device px per source px, from its drawn diagonals.
  double device_per_source = 0;
  if (const auto& plate = frame.view.camera.plate; plate && markers.source.x > 0 && markers.source.y > 0)
    device_per_source = (std::hypot((*plate)[2].x - (*plate)[0].x, (*plate)[2].y - (*plate)[0].y) +
                         std::hypot((*plate)[3].x - (*plate)[1].x, (*plate)[3].y - (*plate)[1].y)) /
                        (2 * std::hypot(markers.source.x, markers.source.y));
  frame.view.magnify = renderer::solve_residual_magnify(device_per_source, projection.device_scale);
  return frame;
}

std::optional<TrackingResidualHit> pick_solve_residual(core::EditorServices& editor, const TrackingCanvasMarkers& markers, const core::CanvasProjection& projection,
                                                       core::Point view_point, double radius) {
  if (!editor.tracking.show_residuals) return std::nullopt;
  const auto frame = tracking_residual_overlay(editor, markers, projection);
  if (!frame) return std::nullopt;
  const auto& residuals = frame->buffer->residuals();
  const core::Point at{view_point.x * projection.device_scale, view_point.y * projection.device_scale};
  if (!inside_plate(frame->view.camera.plate, at)) return std::nullopt;
  double best = radius * projection.device_scale;
  std::optional<std::uint32_t> nearest;
  // The drawn lines of the frame (the marks lie on them; a long one cut at the screen cap), the overlay's own model on the CPU.
  const auto cap = renderer::solve_residual_cap(projection.device_scale);
  for (const auto e : frame->buffer->drawn(frame->view.frame))
    if (const auto segment = renderer::solve_residual_device(residuals, e, frame->view.camera, frame->view.magnify, cap))
      if (const double d = segment_distance(at, segment->tracked, segment->end); d <= best) { best = d; nearest = e; }
  if (!nearest) return std::nullopt;
  const auto& errors = *residuals.errors;
  return TrackingResidualHit{errors.solve->tracks[errors.entries[*nearest].record].track, errors.solve->cameras[frame->view.frame].pts};
}

std::optional<TrackingRepairHit> tracking_repair_at(core::EditorServices& editor, const core::CanvasProjection& projection, QPointF view_point) {
  if (editor.tracking.scene_pick().kind != core::TrackingCommands::ScenePickKind::none) return std::nullopt;
  const auto markers = tracking_canvas_markers(editor, false);
  if (!markers) return std::nullopt;
  const auto* camera = tracking_displayed_camera(editor, *markers);
  if (!camera) return std::nullopt;
  const core::Point view{view_point.x(), view_point.y()};
  std::optional<core::Uuid> track;
  if (const auto hit = pick_solve_residual(editor, *markers, projection, view, 5)) track = hit->track;
  else if (editor.tracking.show_point_cloud) track = pick_point_cloud(editor, *markers, projection, view, renderer::point_cloud_radius(1));
  const auto& document = editor.session.document();
  const auto* intent = track ? document.motion_tracking.find(markers->tracker) : nullptr;
  if (!intent || !intent->points.find(*track)) return std::nullopt;
  return TrackingRepairHit{markers->tracker, *track, document.motion_tracking.footage(markers->tracker), camera->pts};
}

std::vector<core::Uuid> tracking_repair_tracks(core::EditorServices& editor, core::Uuid tracker, core::Uuid clicked) {
  const auto& selected = editor.tracking.selected_tracks(tracker);
  if (std::ranges::find(selected, clicked) != selected.end()) return selected;
  return {clicked};
}

void add_tracking_repair_menu(QMenu& parent, core::EditorServices& editor, const TrackingRepairHit& hit, std::function<void()> changed,
                              std::function<void(QString)> failed) {
  const auto* intent = editor.session.document().motion_tracking.find(hit.tracker);
  const auto* point = intent ? intent->points.find(hit.track) : nullptr;
  if (!point || !intent->solve) return;
  const auto tracks = tracking_repair_tracks(editor, hit.tracker, hit.track);
  // Disable Observation needs an observation of the solve on this frame (of one of the tracks).
  const auto* camera = core::solved_camera_at(*intent->solve, hit.pts);
  const auto observed = camera && std::ranges::any_of(tracks, [&](core::Uuid id) {
    const auto* record = core::solved_track(*intent->solve, id);
    const auto index = std::uint32_t(camera - intent->solve->cameras.data());
    return record && std::ranges::any_of(record->observations, [&](const core::SolvedObservation& o) { return o.camera == index; });
  });
  parent.addSeparator();
  auto* menu = parent.addMenu(tracks.size() > 1 ? QStringLiteral("Observations · %1 Tracks").arg(tracks.size())
                                                : QString::fromStdString("Observation · " + point->name));
  menu->setObjectName(QStringLiteral("tracking.solve.repair-menu"));
  menu->setToolTipsVisible(true);
  // The keyboard path is the Solve Errors dialog's (D, B, Shift+D): the canvas has no such keys, so its menu shows none.
  using Extent = core::TrackingCommands::DisableExtent;
  const auto add = [&](const QString& label, const QString& name, Extent extent, bool enabled) {
    auto* action = menu->addAction(label);
    action->setObjectName(name);
    action->setToolTip(attribute_tooltip(name));
    action->setEnabled(enabled);
    QObject::connect(action, &QAction::triggered, menu, [&editor, hit, tracks, extent, changed, failed] {
      const auto result = editor.tracking.disable_observations(hit.tracker, tracks, hit.pts, extent);
      if (!result.ok && !result.message.empty()) failed(QString::fromStdString(result.message));
      changed();
    });
  };
  add(QStringLiteral("Disable Observation"), QStringLiteral("tracking.solve.menu.disable"), Extent::observation, observed);
  add(QStringLiteral("Disable Bad Run"), QStringLiteral("tracking.solve.menu.disable-run"), Extent::bad_run, observed);
  add(QStringLiteral("Disable to Track End"), QStringLiteral("tracking.solve.menu.disable-to-end"), Extent::to_end, true);
}

std::size_t tracking_solve_cache_bytes() {
  std::size_t bytes{};
  std::vector<const void*> counted;
  const auto once = [&](const void* p) { if (!p || std::ranges::find(counted, p) != counted.end()) return false; counted.push_back(p); return true; };
  for (const auto& entry : errors_cache) if (entry.errors && once(entry.errors.get())) bytes += core::solve_errors_bytes(*entry.errors);
  for (const auto& entry : residuals_cache) {
    if (entry.errors && once(entry.errors.get())) bytes += core::solve_errors_bytes(*entry.errors);
    if (entry.residuals && once(entry.residuals.get())) bytes += core::solve_residuals_bytes(*entry.residuals);
    for (const auto* marks : {entry.disabled.get(), entry.edited.get()}) if (marks && once(marks)) bytes += core::solve_residual_marks_bytes(*marks);
    if (entry.buffer && once(entry.buffer.get())) bytes += entry.buffer->bytes();
  }
  return bytes;
}
std::vector<const core::CameraSolve*> tracking_solve_cached_solves() {
  std::vector<const core::CameraSolve*> solves;
  const auto add = [&](const std::shared_ptr<const core::SolveErrors>& errors) {
    if (errors && std::ranges::find(solves, errors->solve.get()) == solves.end()) solves.push_back(errors->solve.get());
  };
  for (const auto& entry : errors_cache) add(entry.errors);
  for (const auto& entry : residuals_cache) add(entry.errors);
  return solves;
}
} // namespace vecto::ui::windows
