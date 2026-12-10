#include "vecto/platform/environment.hpp"
#include "vecto/core/tracking_progress.hpp"
#include "product_canvas.hpp"
#include "tracking_canvas.hpp"
#include "tracking_canvas_handles.hpp"
#include "tracking_point_cloud.hpp"
#include "tracking_solve_residuals.hpp"
#include "tracking_scene_canvas.hpp"
#include "tracking_sampling.hpp"
#include "tracking_surface_canvas.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/tracking_commands.hpp"
#include "vecto/core/video_retime_draw.hpp"
#include "vecto/core/node_graph_commands.hpp"
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtWidgets/QApplication>
#include <algorithm>
#include <tuple>
#include <unordered_map>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace vecto::ui::windows {
std::optional<core::Point> tracking_view_to_source(const core::Document& document, core::Uuid footage,
    const core::SourceImageDomain& domain, const core::CanvasProjection& projection, core::Point view,
    std::span<const core::AnimationSample> writes) {
  const auto* image = document.raster.find_image(footage);
  const auto world = document.world_matrix(footage);
  const auto inverse = world ? core::inverse(*world) : std::nullopt;
  if (!image || !inverse || !domain.width || !domain.height || image->width <= 0 || image->height <= 0) return {};
  // A perspective-stabilized plate: the displayed position maps back through the plate warp.
  const auto raw = core::tracking_plate_warp(document, footage, writes).to_raw(core::transform_point(*inverse, projection.view_to_world(view)));
  if (!raw) return {};
  // Decoder pixels are already oriented. The authored image rectangle includes
  // its imported pixel-aspect correction; applying either a second time is wrong.
  return tracking_local_to_source(*raw, {double(domain.width), double(domain.height)}, {image->width, image->height});
}
core::ActionResult place_tracking_point(core::EditorServices& editor, const core::CanvasProjection& projection, core::Point view) {
  const auto result = [&]() -> core::ActionResult {
    const auto footage = editor.tracking.armed_footage();
    if (!footage) return {false, "Activate Point Track first"};
    const auto& document = editor.session.displayed_document();
    const auto* image = document.raster.find_image(*footage);
    if (!image || !image->video_source || !document.effective_visibility(*footage))
      return {false, "The footage is hidden or missing"};
    // Fresh and resident cached frames alike: the plate's identity and domain, never its pixels.
    const auto displayed = core::displayed_source_plate(editor.frame.scene(), *footage);
    if (!displayed) return {false, "No displayed source frame available"};
    const auto source = tracking_view_to_source(document, *footage, displayed->domain, projection, view,
                                                editor.node_graphs.graph_evaluation().writes);
    if (!source) return {false, "The footage has no invertible placement"};
    return editor.tracking.place(*source, *displayed);
  }();
  if (!result.ok) editor.tracking.status(result.message);
  return result;
}
core::Point TrackingCanvasMarkers::to_world(core::Point p) const {
  const auto local = tracking_source_to_local(p, source, object);
  return core::transform_point(world, plate.to_displayed(local).value_or(local));
}
std::optional<TrackingCanvasMarkers> tracking_canvas_markers(core::EditorServices& editor, bool tracker_selected_only) {
  // Shown while the tracker or its footage is the primary selection, on fresh and
  // resident cached frames alike (the plate's identity, never its pixels).
  const auto& document = editor.session.displayed_document();
  const auto selected = editor.session.selection().primary;
  const auto* tracker = selected ? document.motion_tracking.find(*selected) : nullptr;
  if (!tracker && selected && !tracker_selected_only) tracker = document.motion_tracking.for_footage(*selected);
  // A scene pick (TRACK-003 T3b) shows its tracker whatever is selected (placing artwork selects it).
  if (const auto& pick = editor.tracking.scene_pick(); pick.kind != core::TrackingCommands::ScenePickKind::none)
    tracker = document.motion_tracking.find(pick.tracker);
  if (!tracker) return std::nullopt;
  const auto footage = document.motion_tracking.footage(tracker->owner);
  const auto* image = document.raster.find_image(footage);
  const auto world = document.world_matrix(footage);
  if (!image || !world || !tracker->source.width || !tracker->source.height) return std::nullopt;
  thread_local std::vector<core::TrackingMarkerView> views;
  const auto inputs = editor.tracking.analysis_inputs(tracker->owner);
  core::displayed_tracking_markers(document, editor.frame.scene(), editor.tracking.progress(), *tracker, views,
      editor.tracking.exclusion(tracker->owner).get(), &inputs);
  return TrackingCanvasMarkers{tracker->owner, &views, *world, core::tracking_plate_warp(document, footage, editor.node_graphs.graph_evaluation().writes),
      {double(tracker->source.width), double(tracker->source.height)}, {image->width, image->height}, tracker->lens};
}
TrackingMarkerLod tracking_marker_lod(core::EditorServices& editor, const TrackingCanvasMarkers& markers) {
  const auto& views = *markers.views;
  TrackingMarkerLod lod;
  lod.dense = views.size() > kTrackingDenseMarkers;
  // Full boxes only where they stay readable: a small session or a small selection.
  if (lod.dense) {
    std::size_t selected{};
    for (const auto& view : views) selected += editor.tracking.track_selected(markers.tracker, view.id);
    lod.selected_boxes = selected <= kTrackingDenseMarkers;
  }
  return lod;
}
void build_tracking_overlay(core::EditorServices& editor, const TrackingCanvasMarkers& markers, const TrackingEditPreview& preview,
    renderer::TrackingOverlay& overlay) {
  overlay.points.clear(); overlay.states.clear(); overlay.markers.clear(); overlay.selected_points.clear(); overlay.surfaces.clear();
  append_tracking_surface_picks(editor, overlay);
  std::size_t outlines{}; // level of detail: unselected dense surfaces draw their quad edges up to a limit
  const auto& views = *markers.views;
  const auto lod = tracking_marker_lod(editor, markers);
  const auto drag = preview.move;
  const bool dragging = drag.x != 0 || drag.y != 0;
  // A marker whose dragged position would leave the usable footage stays put (as on commit).
  const core::SourceImageDomain domain{static_cast<std::uint32_t>(markers.source.x), static_cast<std::uint32_t>(markers.source.y)};
  if (lod.dense) { overlay.points.reserve(views.size()); overlay.states.reserve(views.size()); }
  for (const auto& view : views) {
    const bool selected = editor.tracking.track_selected(markers.tracker, view.id);
    auto position = view.position;
    // A locked marker, or one on a frame where its Enabled is off, never previews an edit (the
    // commands refuse both) and shows no handles or attach diamond (excluded: the dashed box only).
    const bool editable = selected && !view.locked && !view.excluded;
    if (view.surface) {
      // A surface: its (previewed) quad, region and grid; its marker is the quad's centre.
      const auto quad = previewed_surface(view, editable, preview, markers.source, markers.lens);
      position = core::surface_centre(quad, markers.lens);
      const bool full = lod.full(selected);
      if (full || outlines++ < kTrackingDenseSurfaces)
        overlay.surfaces.push_back(tracking_surface_overlay(editor, markers, view, selected || views.size() == 1, editable, !full, preview));
    } else if (editable && dragging && core::tracking_position_usable({position.x + drag.x, position.y + drag.y}, domain))
      position = {position.x + drag.x, position.y + drag.y};
    if (!lod.full(selected)) {
      overlay.points.push_back(markers.to_world(position));
      if (selected) overlay.selected_points.push_back(overlay.points.back());
      overlay.states.push_back(view.lost ? renderer::TrackingMarkerState::lost : view.excluded ? renderer::TrackingMarkerState::excluded :
          view.disabled ? renderer::TrackingMarkerState::disabled : view.older ? renderer::TrackingMarkerState::older :
          renderer::TrackingMarkerState::tracked);
      continue;
    }
    renderer::TrackingMarker marker;
    marker.center = markers.to_world(position);
    marker.lost = view.lost; marker.older = view.older; marker.disabled = view.disabled; marker.excluded = view.excluded;
    marker.locked = view.locked; marker.selected = selected || views.size() == 1;
    marker.handles = editable; marker.badge = view.lost;
    const auto box = [&](core::TrackingExtent r) { return std::array<core::Point, 4>{markers.to_world({position.x - r.x, position.y - r.y}),
        markers.to_world({position.x + r.x, position.y - r.y}), markers.to_world({position.x + r.x, position.y + r.y}),
        markers.to_world({position.x - r.x, position.y + r.y})}; };
    auto pattern = view.pattern, search = view.search;
    auto attach = view.attach;
    if (view.surface) {
      // No boxes: the badge and the lock sit at the quad's top corners.
      marker.surface = true;
      for (std::size_t i = 0; i < 4; ++i) marker.pattern[i] = overlay.surfaces.back().corners[i];
      marker.search = marker.pattern;
      if (editable) attach = {attach.x + preview.attach.x, attach.y + preview.attach.y};
      marker.attach = markers.to_world({position.x + attach.x, position.y + attach.y});
      marker.attached = !view.excluded && (attach.x != 0 || attach.y != 0);
      overlay.markers.push_back(marker);
      continue;
    }
    if (editable && preview.box >= 0)
      std::tie(pattern, search) = core::tracking_resized_boxes(pattern, search, preview.box, preview.axis, preview.extent, view.position,
          markers.source.x, markers.source.y);
    if (editable) attach = {attach.x + preview.attach.x, attach.y + preview.attach.y};
    marker.pattern = box(pattern); marker.search = box(search);
    marker.attach = markers.to_world({position.x + attach.x, position.y + attach.y});
    marker.attached = !view.excluded && (attach.x != 0 || attach.y != 0);
    overlay.markers.push_back(marker);
  }
}
void ProductCanvas::append_tracking_overlay(renderer::CanvasOverlay& overlay) const {
  append_scene_pick_label(editor_, current_projection(), devicePixelRatioF(), size(), overlay);
  release_tracking_solve_caches(editor_);
  static const bool profile = vecto::platform::environment_set("VECTO_TRACKING_PROFILE");
  const auto began = std::chrono::steady_clock::now();
  // Track target sampling shows every visible tracker's markers, whatever is selected.
  if (editor_.tracking.sampling()) return build_tracking_sampling_overlay(editor_, overlay.tracking);
  const auto markers = tracking_canvas_markers(editor_, false);
  if (!markers) return;
  const auto* gesture = tracking_gesture_;
  const bool editing = gesture && gesture->mode() != TrackingCanvasGesture::Mode::box && gesture->tracker() == markers->tracker;
  build_tracking_overlay(editor_, *markers, editing ? gesture->preview() : TrackingEditPreview{}, overlay.tracking);
  // Drawn in the renderer's working pixels, which a turned view turns afterwards.
  if (auto cloud = tracking_point_cloud(editor_, *markers, working_projection())) {
    overlay.tracking.cloud = std::move(cloud->buffer); overlay.tracking.cloud_view = std::move(cloud->view);
  }
  if (auto residuals = tracking_residual_overlay(editor_, *markers, working_projection())) {
    overlay.tracking.residuals = std::move(residuals->buffer); overlay.tracking.residual_view = std::move(residuals->view);
  }
  if (gesture && gesture->mode() == TrackingCanvasGesture::Mode::box && gesture->moved()) {
    // The shared marquee: same paint and quad as object marquee selection.
    const auto projection = current_projection();
    const QRectF bounds = QRectF(gesture->start(), gesture->current()).normalized();
    const std::array<QPointF, 4> corners{{bounds.topLeft(), bounds.topRight(), bounds.bottomRight(), bounds.bottomLeft()}};
    overlay.show_marquee = true; overlay.marquee_dashed = false;
    for (std::size_t i = 0; i < corners.size(); ++i) overlay.world_quad[i] = projection.view_to_world({corners[i].x(), corners[i].y()});
  }
  if (profile) {
    static double total{}, worst{}; static int frames{};
    const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
    total += ms; worst = std::max(worst, ms);
    if (++frames == 120) {
      std::fprintf(stderr, "tracking overlay build: %zu markers, mean %.3f ms, max %.3f ms\n", markers->views->size(), total / frames, worst);
      total = worst = 0; frames = 0;
    }
  }
}
// --- Hit grid ---------------------------------------------------------------------------
void TrackingHitGrid::build(std::vector<core::Point> points, double cell) {
  points_ = std::move(points); cell_ = cell; cells_.clear(); cells_.reserve(points_.size());
  for (std::uint32_t i = 0; i < points_.size(); ++i)
    cells_.emplace_back(key(std::int64_t(std::floor(points_[i].x / cell_)), std::int64_t(std::floor(points_[i].y / cell_))), i);
  std::ranges::sort(cells_);
}
std::optional<std::size_t> TrackingHitGrid::nearest(core::Point p, double radius) const {
  std::optional<std::size_t> best;
  double distance = radius * radius;
  const auto x0 = std::int64_t(std::floor((p.x - radius) / cell_)), x1 = std::int64_t(std::floor((p.x + radius) / cell_));
  const auto y0 = std::int64_t(std::floor((p.y - radius) / cell_)), y1 = std::int64_t(std::floor((p.y + radius) / cell_));
  for (auto x = x0; x <= x1; ++x) for (auto y = y0; y <= y1; ++y) {
    const auto k = key(x, y);
    for (auto at = std::ranges::lower_bound(cells_, std::pair{k, std::uint32_t{}}); at != cells_.end() && at->first == k; ++at) {
      const auto& q = points_[at->second];
      const auto d = (q.x - p.x) * (q.x - p.x) + (q.y - p.y) * (q.y - p.y);
      // Ties go to the later (topmost drawn) marker.
      if (d < distance || (d == distance && best && at->second > *best)) { distance = d; best = at->second; }
    }
  }
  return best;
}
std::vector<std::size_t> TrackingHitGrid::inside(core::Point a, core::Point b) const {
  const auto lo = core::Point{std::min(a.x, b.x), std::min(a.y, b.y)}, hi = core::Point{std::max(a.x, b.x), std::max(a.y, b.y)};
  std::vector<std::size_t> result;
  const auto x0 = std::int64_t(std::floor(lo.x / cell_)), x1 = std::int64_t(std::floor(hi.x / cell_));
  const auto y0 = std::int64_t(std::floor(lo.y / cell_)), y1 = std::int64_t(std::floor(hi.y / cell_));
  if ((x1 - x0 + 1) * (y1 - y0 + 1) > std::int64_t(points_.size())) {
    // A box larger than the marker count: a linear pass is cheaper than visiting cells.
    for (std::size_t i = 0; i < points_.size(); ++i)
      if (points_[i].x >= lo.x && points_[i].x <= hi.x && points_[i].y >= lo.y && points_[i].y <= hi.y) result.push_back(i);
    return result;
  }
  for (auto x = x0; x <= x1; ++x) for (auto y = y0; y <= y1; ++y) {
    const auto k = key(x, y);
    for (auto at = std::ranges::lower_bound(cells_, std::pair{k, std::uint32_t{}}); at != cells_.end() && at->first == k; ++at) {
      const auto& q = points_[at->second];
      if (q.x >= lo.x && q.x <= hi.x && q.y >= lo.y && q.y <= hi.y) result.push_back(at->second);
    }
  }
  std::ranges::sort(result);
  return result;
}
// --- Gestures ---------------------------------------------------------------------------
TrackingCanvasGesture::TrackingCanvasGesture(ProductCanvas& canvas, Mode mode, core::Uuid tracker, QPointF start, bool additive)
    : QObject(&canvas), canvas_(canvas), mode_(mode), tracker_(tracker), start_(start), current_(start), additive_(additive) {
  canvas.installEventFilter(this);
}
TrackingEditPreview TrackingCanvasGesture::preview() const noexcept {
  TrackingEditPreview preview;
  if (mode_ == Mode::drag) preview.move = delta_;
  else if (mode_ == Mode::attach) preview.attach = delta_;
  else if (mode_ == Mode::resize) {
    preview.box = box_; preview.axis = axis_; preview.extent = sign_ * (axis_ ? delta_.y : delta_.x);
  } else if (mode_ == Mode::corner || mode_ == Mode::region) {
    preview.track = handle_track_; preview.handle = delta_;
    (mode_ == Mode::corner ? preview.corner : preview.vertex) = handle_;
  }
  return preview;
}
bool TrackingCanvasGesture::eventFilter(QObject*, QEvent* event) {
  switch (event->type()) {
    case QEvent::MouseMove: {
      const auto* mouse = static_cast<QMouseEvent*>(event);
      current_ = mouse->position();
      moved_ = moved_ || (current_ - start_).manhattanLength() >= QApplication::startDragDistance();
      canvas_.tracking_gesture_moved();
      return true;
    }
    case QEvent::MouseButtonRelease:
      if (static_cast<QMouseEvent*>(event)->button() != Qt::LeftButton) return true;
      current_ = static_cast<QMouseEvent*>(event)->position();
      canvas_.tracking_gesture_finished(true);
      return true;
    case QEvent::KeyPress:
      if (static_cast<QKeyEvent*>(event)->key() != Qt::Key_Escape) return false;
      canvas_.tracking_gesture_finished(false);
      return true;
    case QEvent::MouseButtonPress: case QEvent::MouseButtonDblClick: return true;
    default: return false;
  }
}
namespace {
// The view positions of the tracker's markers on the displayed frame.
std::vector<core::Point> marker_view_points(const TrackingCanvasMarkers& markers, const core::CanvasProjection& projection) {
  std::vector<core::Point> points;
  points.reserve(markers.views->size());
  for (const auto& view : *markers.views) points.push_back(projection.world_to_view(markers.to_world(view.position)));
  return points;
}
} // namespace
std::optional<std::size_t> hit_tracking_marker(const TrackingCanvasMarkers& markers, const core::CanvasProjection& projection, core::Point view) {
  TrackingHitGrid grid; grid.build(marker_view_points(markers, projection));
  // A surface is pressed by its centre, or else anywhere on its quad (inside or on an edge).
  if (const auto hit = grid.nearest(view, 7)) return hit;
  return hit_tracking_surface(markers, projection, view);
}
std::optional<std::size_t> hit_tracking_marker_ring(const TrackingCanvasMarkers& markers, const core::CanvasProjection& projection, core::Point view) {
  TrackingHitGrid grid; grid.build(marker_view_points(markers, projection));
  return grid.nearest(view, kTrackingMarkerRingRadius);
}
bool ProductCanvas::tracking_press(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton || tracking_gesture_) return false;
  // A running scene pick (alignment or placement) takes clicks on the plate (tracking_scene_canvas.hpp).
  if (scene_pick_press(editor_, current_projection(), {event->position().x(), event->position().y()})) {
    submit_scene_and_overlays(); changed_(); event->accept(); return true;
  }
  const auto armed = editor_.tracking.armed_footage();
  // Marker clicks, drags and boxes belong to the selection tool; drawing tools keep the canvas.
  const bool other_tool = node_tool_active_ || corner_tool_active_ || pen_tool_active_ || pencil_tool_active_ || knife_tool_active_ ||
      blob_brush_tool_active_ || text_tool_active_ || artistic_text_tool_active_ || point_cloud_tool_active_ || paint_field_tool_active_ ||
      gradient_tool_active_ || stroke_width_tool_active_ || blend_tool_active_ || shape_builder_tool_active_ || pixel_selection_tool_active_ ||
      fill_tool_active_ || primitive_tool_kind_.has_value();
  if (other_tool && !armed) return false;
  const auto markers = tracking_canvas_markers(editor_, true);
  const auto view = core::Point{event->position().x(), event->position().y()};
  const auto projection = current_projection();
  const bool shift = event->modifiers().testFlag(Qt::ShiftModifier);
  const auto running = [&] {
    if (!editor_.tracking.progress().running) return false;
    // A running analysis owns the tracks: refuse the edit up front, never preview it.
    editor_.tracking.status("Stop the current analysis before correcting a track");
    changed_(); event->accept(); return true;
  };
  const auto resize = [&](const TrackingHandleHit& edge) {
    if (running()) return true;
    tracking_gesture_ = new TrackingCanvasGesture(*this, TrackingCanvasGesture::Mode::resize, markers->tracker, event->position(), false);
    tracking_gesture_->set_edge(edge.box, edge.axis, edge.sign);
    update_overlays(); event->accept(); return true;
  };
  if (armed && editor_.tracking.surface_armed()) {
    // Surface Track picking owns every click (corners may sit on other markers or off the frame).
    const auto result = place_tracking_point(editor_, projection, view);
    if (result.ok) submit_scene_and_overlays(); else update_overlays();
    changed_(); event->accept(); return true;
  }
  if (markers && !markers->views->empty()) {
    // A lost marker's badge navigates to its loss; an offset attach point drags its offset; a
    // drawn edge handle resizes its box (it wins over the crosshair under it).
    if (const auto handle = hit_tracking_handle(editor_, *markers, projection, view, false)) {
      if (handle->kind == TrackingHandleKind::badge) {
        if (const auto result = editor_.tracking.go_to_loss(markers->tracker, handle->track); !result.ok) editor_.tracking.status(result.message);
        submit_scene_and_overlays(); changed_(); event->accept(); return true;
      }
      if (handle->kind == TrackingHandleKind::edge) return resize(*handle);
      if (handle->kind == TrackingHandleKind::corner || handle->kind == TrackingHandleKind::region) {
        // A surface corner (a key on this frame) or region vertex (the next run's region).
        if (running()) return true;
        tracking_gesture_ = new TrackingCanvasGesture(*this, handle->kind == TrackingHandleKind::corner ? TrackingCanvasGesture::Mode::corner :
            TrackingCanvasGesture::Mode::region, markers->tracker, event->position(), false);
        tracking_gesture_->set_handle(handle->track, handle->box);
        update_overlays(); event->accept(); return true;
      }
      tracking_gesture_ = new TrackingCanvasGesture(*this, TrackingCanvasGesture::Mode::attach, markers->tracker, event->position(), false);
      update_overlays(); event->accept(); return true;
    }
    if (const auto hit = hit_tracking_marker(*markers, projection, view)) {
      const auto id = (*markers->views)[*hit].id;
      auto selected = editor_.tracking.selected_tracks(markers->tracker);
      if (shift) {
        // Shift-click toggles a marker in the track selection.
        if (const auto at = std::ranges::find(selected, id); at != selected.end()) selected.erase(at); else selected.push_back(id);
        editor_.tracking.select_tracks(markers->tracker, std::move(selected));
        update_overlays(); changed_(); event->accept(); return true;
      }
      // A selected marker drags (every selected marker on this frame). An unselected one is
      // selected by a click; dragging from it draws a box instead, so dense sessions where
      // markers cover the footage can still box-select.
      if (!editor_.tracking.track_selected(markers->tracker, id)) {
        tracking_gesture_ = new TrackingCanvasGesture(*this, TrackingCanvasGesture::Mode::box, markers->tracker, event->position(), false);
        tracking_gesture_->set_clicked(id);
        event->accept(); return true;
      }
      // A locked track refuses correction and attach drags up front (no preview).
      const auto view_of = std::ranges::find((*markers->views), id, &core::TrackingMarkerView::id);
      if (view_of != markers->views->end() && view_of->locked && std::ranges::all_of(*markers->views, [&](const core::TrackingMarkerView& v) {
            return !editor_.tracking.track_selected(markers->tracker, v.id) || v.locked; })) {
        editor_.tracking.status(core::tracking_locked_text(1));
        changed_(); event->accept(); return true;
      }
      // Ctrl-drag moves the attach point instead of correcting the track.
      if (event->modifiers().testFlag(Qt::ControlModifier)) {
        tracking_gesture_ = new TrackingCanvasGesture(*this, TrackingCanvasGesture::Mode::attach, markers->tracker, event->position(), false);
        update_overlays(); event->accept(); return true;
      }
      if (running()) return true;
      tracking_gesture_ = new TrackingCanvasGesture(*this, TrackingCanvasGesture::Mode::drag, markers->tracker, event->position(), false);
      update_overlays(); event->accept(); return true;
    }
    // The rest of a drawn box edge also resizes the box about the feature.
    if (const auto edge = hit_tracking_handle(editor_, *markers, projection, view, true); edge && edge->kind == TrackingHandleKind::edge)
      return resize(*edge);
  }
  if (armed) {
    const auto result = place_tracking_point(editor_, projection, view);
    if (result.ok) submit_scene_and_overlays();
    changed_(); event->accept(); return true;
  }
  if (!markers || markers->views->empty()) return false;
  // Empty footage area while the tracker is selected: box-select its markers. Artwork over the
  // footage (anything the click hits but the footage and its tracker) keeps ordinary selection.
  // The top hit's own draw item decides, so footage a deformer wraps still box-selects.
  const auto& document = editor_.session.displayed_document();
  const auto footage = document.motion_tracking.footage(markers->tracker);
  const auto world = projection.view_to_world(view);
  for (const auto* item : editor_.frame.hit_order(world)) {
    if (!editor_.frame.hits(*item, world, 3.0 / projection.scale) ||
        !editor_.session.document().contains_node(editor_.evaluation.canvas_selection_owner(*item))) continue;
    if (item->owner != footage && item->owner != markers->tracker) return false;
    break;
  }
  const auto plate = core::displayed_source_plate(editor_.frame.scene(), footage);
  const auto source = plate ? tracking_view_to_source(document, footage, plate->domain, projection, view,
                                                      editor_.node_graphs.graph_evaluation().writes) : std::nullopt;
  if (!source || source->x < 0 || source->y < 0 || source->x >= markers->source.x || source->y >= markers->source.y) return false;
  tracking_gesture_ = new TrackingCanvasGesture(*this, TrackingCanvasGesture::Mode::box, markers->tracker, event->position(), shift);
  // A landmark of the camera solve's point cloud is the lowest-priority hit (review M2): only here,
  // after the markers, handles, artwork over the footage and the plate bounds, and only as a click:
  // the press starts the ordinary box, a click without moving selects the landmark's track (Shift
  // toggles it), a drag still box-selects. Tracks not observed on this frame are reachable this way.
  // A drawn residual (TRACK-004 T4c) picks the same way, before the landmarks: a click selects its track.
  if (const auto hit = pick_solve_residual(editor_, *markers, projection, view, 5)) tracking_gesture_->set_clicked(hit->track);
  else if (const auto track = pick_point_cloud(editor_, *markers, projection, view, 6)) tracking_gesture_->set_clicked(*track);
  event->accept(); return true;
}
void ProductCanvas::tracking_gesture_moved() {
  auto* gesture = tracking_gesture_;
  if (!gesture) return;
  if (gesture->mode() != TrackingCanvasGesture::Mode::box) {
    // Synchronous preview: the dragged markers, edges or attach points follow the pointer in this event.
    const auto& document = editor_.session.displayed_document();
    const auto footage = document.motion_tracking.footage(gesture->tracker());
    const auto plate = core::displayed_source_plate(editor_.frame.scene(), footage);
    const auto projection = current_projection();
    const auto a = plate ? tracking_view_to_source(document, footage, plate->domain, projection, {gesture->start().x(), gesture->start().y()}, editor_.node_graphs.graph_evaluation().writes) : std::nullopt;
    const auto b = plate ? tracking_view_to_source(document, footage, plate->domain, projection, {gesture->current().x(), gesture->current().y()}, editor_.node_graphs.graph_evaluation().writes) : std::nullopt;
    gesture->set_delta(a && b && gesture->moved() ? core::Point{b->x - a->x, b->y - a->y} : core::Point{});
  }
  update_overlays();
}
void ProductCanvas::tracking_gesture_finished(bool commit) {
  auto* gesture = tracking_gesture_;
  if (!gesture) return;
  tracking_gesture_ = nullptr;
  removeEventFilter(gesture);
  gesture->deleteLater();
  const auto tracker = gesture->tracker();
  if (commit && gesture->mode() == TrackingCanvasGesture::Mode::drag && gesture->moved()) {
    // One correction (one undo step) for every dragged marker on this frame.
    const auto delta = gesture->delta();
    std::vector<std::pair<core::Uuid, core::Point>> positions;
    if (const auto markers = tracking_canvas_markers(editor_, true); markers && markers->tracker == tracker)
      for (const auto& view : *markers->views)
        if (editor_.tracking.track_selected(tracker, view.id)) positions.emplace_back(view.id, core::Point{view.position.x + delta.x, view.position.y + delta.y});
    if (!positions.empty()) {
      // Partial corrections report their skipped tracks in the tracker status themselves.
      const auto result = editor_.tracking.correct(tracker, positions);
      if (!result.ok) editor_.tracking.status(result.message);
    }
    submit_scene_and_overlays();
  } else if (commit && (gesture->mode() == TrackingCanvasGesture::Mode::corner || gesture->mode() == TrackingCanvasGesture::Mode::region) &&
      gesture->moved()) {
    if (const auto result = commit_tracking_surface_handle(editor_, tracker, gesture->preview()); !result.ok) editor_.tracking.status(result.message);
    submit_scene_and_overlays();
  } else if (commit && gesture->mode() == TrackingCanvasGesture::Mode::resize && gesture->moved()) {
    // Every selected track's boxes change by the same edge delta, each clamped to the frame
    // around its own marker (a track without a marker here uses its seed). One undo step.
    const auto preview = gesture->preview();
    std::vector<core::TrackingCommands::BoxEdit> edits;
    const auto markers = tracking_canvas_markers(editor_, true);
    const auto* intent = editor_.session.document().motion_tracking.find(tracker);
    std::size_t limited{};
    if (intent && markers && markers->tracker == tracker) {
      std::unordered_map<core::Uuid, core::Point> shown;
      for (const auto& view : *markers->views) shown.emplace(view.id, view.position);
      for (const auto& track : intent->points)
        if (const auto* point = &track; editor_.tracking.track_selected(tracker, track.id)) {
          const auto id = track.id;
          const auto at = shown.find(id);
          bool short_of{};
          const auto [pattern, search] = core::tracking_resized_boxes(point->pattern, point->search, preview.box, preview.axis, preview.extent,
              at == shown.end() ? point->seed : at->second, markers->source.x, markers->source.y, &short_of);
          limited += short_of;
          edits.push_back({id, pattern, search});
        }
    }
    if (const auto result = editor_.tracking.set_boxes(tracker, edits); !result.ok) editor_.tracking.status(result.message);
    else if (limited)
      editor_.tracking.status(std::to_string(limited) + (limited == 1 ? " track's box" : " tracks' boxes") +
          " grew less: the frame edge near the marker limits it (a box already larger keeps its size)");
    submit_scene_and_overlays();
  } else if (commit && gesture->mode() == TrackingCanvasGesture::Mode::attach && gesture->moved()) {
    // Every selected track's attach offset moves by the same delta (its value at this frame,
    // keyed when animated). One undo step.
    const auto delta = gesture->delta();
    std::vector<core::TrackingCommands::AttachEdit> edits;
    if (const auto markers = tracking_canvas_markers(editor_, true); markers && markers->tracker == tracker)
      for (const auto& view : *markers->views)
        if (editor_.tracking.track_selected(tracker, view.id)) {
          if (delta.x != 0) edits.push_back({view.id, 0, view.attach.x + delta.x});
          if (delta.y != 0) edits.push_back({view.id, 1, view.attach.y + delta.y});
        }
    if (const auto result = editor_.tracking.edit_attach(tracker, edits, edits.size() > 2 ? "Move Attach Points" : "Move Attach Point"); !result.ok)
      editor_.tracking.status(result.message);
    submit_scene_and_overlays();
  } else if (commit && gesture->mode() == TrackingCanvasGesture::Mode::box) {
    std::vector<core::Uuid> selected = gesture->additive() ? editor_.tracking.selected_tracks(tracker) : std::vector<core::Uuid>{};
    if (!gesture->moved() && !gesture->clicked().empty()) {
      // Shift-click on a landmark toggles its track (markers toggle on press).
      if (const auto at = std::ranges::find(selected, gesture->clicked()); at != selected.end()) selected.erase(at);
      else selected.push_back(gesture->clicked());
    }
    if (gesture->moved()) if (const auto markers = tracking_canvas_markers(editor_, true); markers && markers->tracker == tracker) {
      TrackingHitGrid grid; grid.build(marker_view_points(*markers, current_projection()));
      for (const auto index : grid.inside({gesture->start().x(), gesture->start().y()}, {gesture->current().x(), gesture->current().y()}))
        selected.push_back((*markers->views)[index].id);
    }
    editor_.tracking.select_tracks(tracker, std::move(selected));
    update_overlays();
  } else update_overlays();
  changed_();
}
} // namespace vecto::ui::windows
