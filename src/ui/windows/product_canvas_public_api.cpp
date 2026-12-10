#include "product_canvas.hpp"
#include "hdr_peak_overrides.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/material_object.hpp"
#include "canvas_pixel_preview.hpp"
#include "canvas_separation_preview.hpp"

namespace vecto::ui::windows {
void ProductCanvas::set_particle_viewport(renderer::ParticleViewport value) {
  value.fraction=std::clamp(value.fraction,167772U,16777216U);
  value.editing=false;value.playback=false;
  if(value==particle_viewport_)return;
  particle_viewport_=value;submit_scene();
}


ProductCanvas::ProjectView ProductCanvas::project_view() const {
  const auto* spatial = editor_.frame.editor_camera();
  return {camera_, fit_canvas_view_, spatial ? std::make_shared<core::EditorCameraView>(*spatial) : nullptr,
          view_rotation_};
}

void ProductCanvas::restore_project_view(const ProjectView& view) {
  sync_camera_navigation_document();
  camera_ = view.camera;
  fit_canvas_view_ = view.fitted;
  view_rotation_ = view_rotation_supported() ? view.rotation : core::CanvasViewRotation{};
  presenter_.set_view_rotation(view_rotation_);
  if (viewRotationChanged) viewRotationChanged(view_rotation_);
  editor_.evaluation.set_editor_camera(view.spatial_camera);
  // Another project (switched or closed to): nothing retained for the previous document is reused.
  if (const auto session = editor_.session.document_session_generation(); session != presented_document_session_) {
    presented_document_session_ = session;
    presenter_.document_changed();
  }
  submit_scene();
  if (zoomChanged) zoomChanged(zoom_scale());
}

double ProductCanvas::preview_exposure() const noexcept { return preview_exposure_; }

renderer::TransparencyBackground ProductCanvas::transparency_background() const noexcept {
  return editor_.session.transparency_background();
}

bool ProductCanvas::artboard_bounds_hidden() const noexcept { return hide_artboard_bounds_; }

void ProductCanvas::set_artboard_bounds_hidden(bool hidden) {
  if (hide_artboard_bounds_ == hidden) return;
  hide_artboard_bounds_ = hidden;
  submit_scene();
}

bool ProductCanvas::tile_repeats_visible() const noexcept { return tile_repeats_visible_; }

void ProductCanvas::set_tile_repeats_visible(bool visible) {
  if (tile_repeats_visible_ == visible) return;
  tile_repeats_visible_ = visible;
  submit_scene();
}

bool ProductCanvas::helpers_visible() const noexcept { return helpers_visible_; }

void ProductCanvas::set_helpers_visible(bool visible) {
  if (helpers_visible_ == visible) return;
  helpers_visible_ = visible;
  update_overlays();
}

bool ProductCanvas::set_preview_exposure(double stops) {
  if (!std::isfinite(stops) || stops < -20 || stops > 20) return false;
  if (!presenter_.set_exposure(static_cast<float>(stops))) { report_failure(); return false; }
  preview_exposure_ = stops;
  return true;
}

renderer::HdrPreference ProductCanvas::hdr_preference() const noexcept { return hdr_preference_; }

bool ProductCanvas::set_hdr_preference(renderer::HdrPreference preference) {
  hdr_preference_ = preference;
  if (!presenter_.set_hdr_preference(preference)) { report_failure(); return false; }
  return true;
}

renderer::HdrOutputStatus ProductCanvas::hdr_status() const {
  return presenter_.hdr_status();
}

bool ProductCanvas::set_hdr_peak_override(std::optional<double> nits) {
  if (nits && !valid_hdr_peak(*nits)) return false;
  const QScreen* monitor = screen();
  if (!monitor) return false;
  hdr_peak_monitor_ = hdr_monitor_identity(*monitor);
  store_hdr_peak_override(hdr_peak_monitor_, nits);
  if (!presenter_.set_hdr_peak_override(nits ? std::optional<float>(float(*nits)) : std::nullopt)) {
    report_failure();
    return false;
  }
  return true;
}

void ProductCanvas::sync_hdr_peak_override() {
  const QScreen* monitor = screen();
  const auto identity = monitor ? hdr_monitor_identity(*monitor) : QString();
  if (identity == hdr_peak_monitor_) return;
  hdr_peak_monitor_ = identity;
  const auto nits = identity.isEmpty() ? std::nullopt : stored_hdr_peak_override(identity);
  if (!presenter_.set_hdr_peak_override(nits ? std::optional<float>(float(*nits)) : std::nullopt)) report_failure();
}

bool ProductCanvas::set_display_transform(std::shared_ptr<const color::DisplayTransform> transform) {
  if (!presenter_.set_display_transform(std::move(transform))) {
    if (!presenter_.healthy()) report_failure();
    return false;
  }
  return true;
}

bool ProductCanvas::set_proof(color::ProofPresentation proof) {
  if (!presenter_.set_proof(std::move(proof))) {
    if (!presenter_.healthy()) report_failure();
    return false;
  }
  return true;
}

void ProductCanvas::set_collision_shapes_visible(bool value) { show_collision_shapes_ = value; submit_scene(); }

bool ProductCanvas::collision_shapes_visible() const noexcept { return show_collision_shapes_; }

void ProductCanvas::set_physics_menu(QMenu* menu) { physics_menu_ = menu; }
void ProductCanvas::set_constraints_menu(QMenu* menu) { constraints_menu_ = menu; }

void ProductCanvas::set_creation_menu(QMenu* menu) { creation_menu_ = menu; }

void ProductCanvas::set_image_trace_points_visible(bool value) { show_image_trace_points_ = value; submit_scene(); }

bool ProductCanvas::field_heat_map_visible() const noexcept { return show_field_heat_map_; }
bool ProductCanvas::pixel_preview_visible() const noexcept {
  return pixel_art_preview_ && pixel_art_preview_->enabled();
}
void ProductCanvas::set_pixel_preview_visible(bool value) {
  if (pixel_art_preview_) pixel_art_preview_->set_enabled(value);
}
std::uint8_t ProductCanvas::video_flow_debug() const noexcept { return video_flow_debug_; }
void ProductCanvas::set_video_flow_debug(std::uint8_t mode) {
  if (video_flow_debug_ == mode) return;
  video_flow_debug_ = mode; submit_scene();
}

void ProductCanvas::set_view_rotation(core::CanvasViewRotation rotation, bool settled) {
  if (!view_rotation_supported()) return;
  rotation.degrees = core::normalized_view_degrees(rotation.degrees);
  const bool changed = rotation != view_rotation_;
  view_rotation_ = rotation;
  presenter_.set_view_rotation(rotation, settled);
  // A settled gesture end still re-presents so the presenter can release memory.
  if (!changed && !settled) return;
  submit_scene_and_overlays();
  if (changed && viewRotationChanged) viewRotationChanged(view_rotation_);
}

void ProductCanvas::rotate_view_by(double degrees) {
  set_view_rotation({view_rotation_.degrees + degrees, view_rotation_.flip});
}

void ProductCanvas::reset_view_rotation() { set_view_rotation({}); }

void ProductCanvas::toggle_view_flip() {
  set_view_rotation({view_rotation_.degrees, !view_rotation_.flip});
}

double ProductCanvas::zoom_scale() const {
  const auto projection = current_projection();
  return projection.scale * projection.device_scale;
}

double ProductCanvas::zoom_readout_unit() const {
  for (const auto& board : editor_.frame.scene().artboards) {
    // The readout counts the texture pixels the canvas shows: the preview texture's.
    if (!board.active || board.material_preview_size == 0) continue;
    const auto extent = core::material_texture_extent(board.width, board.height, board.material_preview_size);
    if (extent.scale > 0.0) return extent.scale;
  }
  return 1.0;
}

QPointF ProductCanvas::view_point_for_world(core::Point world) const noexcept {
  const auto view = current_projection().world_to_view(world);
  return {view.x, view.y};
}

core::Point ProductCanvas::world_point_for_view(QPointF view) const noexcept {
  return current_projection().view_to_world({view.x(), view.y()});
}

QRectF ProductCanvas::view_bounds_for_world(core::Rect world) const noexcept {
  const auto projection = current_projection();
  double left = INFINITY, top = INFINITY, right = -INFINITY, bottom = -INFINITY;
  for (const core::Point corner : {core::Point{world.x, world.y}, core::Point{world.x + world.width, world.y},
           core::Point{world.x + world.width, world.y + world.height}, core::Point{world.x, world.y + world.height}}) {
    const auto view = projection.world_to_view(corner);
    left = std::min(left, view.x); right = std::max(right, view.x);
    top = std::min(top, view.y); bottom = std::max(bottom, view.y);
  }
  return QRectF(QPointF(left, top), QPointF(right, bottom));
}

std::optional<QRectF> ProductCanvas::artistic_text_handle_geometry(
    bool start) const {
  const auto layout = artistic_text_handle_layout();
  if (!layout.valid) return std::nullopt;
  const QPointF center = view_point_for_world(start ? layout.start : layout.end);
  return QRectF(center - QPointF(22.0, 22.0), QSizeF(44.0, 44.0));
}

std::optional<QRect> ProductCanvas::extrude_vector_handle_geometry() const {
  const auto layout = extrude_handle_layout();
  if (!layout.visible) return std::nullopt;
  const auto view = current_projection().world_to_view(layout.world_handle);
  return QRect(qRound(view.x) - 6, qRound(view.y) - 6, 12, 12);
}

std::optional<QRect> ProductCanvas::maze_endpoint_handle_geometry(bool start) const {
  const auto layout=maze_handle_layout();
  if (!layout.visible) return std::nullopt;
  const auto view=current_projection().world_to_view(layout.world[start?0:1]);
  return QRect(qRound(view.x)-11,qRound(view.y)-11,22,22);
}

bool ProductCanvas::projection_alignment_valid() const noexcept {
  const auto geometry = find_selected_geometry();
  if (!geometry || !selection_overlay_->overlay_visible()) return false;
  const auto bounds = core::transformed_bounds(
      geometry->local_bounds, geometry->world_matrix);
  const auto projection = current_projection();
  const auto top_left = projection.world_to_view({bounds.x, bounds.y});
  const auto bottom_right = projection.world_to_view(
      {bounds.x + bounds.width, bounds.y + bounds.height});
  const auto expected = QRectF(QPointF(top_left.x, top_left.y),
                               QPointF(bottom_right.x, bottom_right.y))
                            .normalized().toAlignedRect();
  const auto actual = selection_overlay_->selection_geometry();
  const auto center = projection.view_to_world(
      {(top_left.x + bottom_right.x) * 0.5, (top_left.y + bottom_right.y) * 0.5});
  return std::abs(actual.left() - expected.left()) <= 2 &&
      std::abs(actual.top() - expected.top()) <= 2 &&
      std::abs(actual.right() - expected.right()) <= 2 &&
      std::abs(actual.bottom() - expected.bottom()) <= 2 &&
      center.x >= bounds.x && center.x <= bounds.x + bounds.width &&
      center.y >= bounds.y && center.y <= bounds.y + bounds.height;
}

void ProductCanvas::append_recording_path(renderer::CanvasOverlay& overlay) const {
  recording_path_.reset();
  const auto& document=editor_.session.displayed_document();
  const core::GroupIntent* cursor{};
  const auto eligible=[&](const core::Uuid& id) {
    const auto* group=document.find_group(id);
    return group && group->recording && group->recording->kind==core::RecordingOverlayKind::cursor ? group : nullptr;
  };
  if (editor_.session.selection().primary) cursor=eligible(*editor_.session.selection().primary);
  if (!cursor) for (const auto& id:editor_.session.selection().ordered) if ((cursor=eligible(id))) break;
  const auto* video=cursor ? document.raster.find_image(cursor->recording->video) : nullptr;
  if (!video || !video->video || !video->recording_source) { recording_path_job_.request({}); return; }
  const auto& clip=*video->video;
  const double seconds=editor_.timeline.current_frame()/editor_.timeline.active_timeline().fps-clip.start_seconds+clip.source_in;
  const double center=std::clamp(seconds,clip.source_in,core::video_source_out(clip));
  const double first=std::max(clip.source_in,std::floor(center)-4);
  const double last=std::min(core::video_source_out(clip),std::floor(center)+4);
  recording_path_job_.request({video->recording_source,cursor->recording->cleanup,first,last,clip.source_in,core::video_source_out(clip)});
  const auto path=recording_path_job_.poll(); const auto world=document.world_matrix(video->id);
  if (!path || !world) return;
  recording_path_=renderer::RecordingPathOverlay{path,*world,video->width,video->height,seconds,
      core::recording_cleanup_active(cursor->recording->cleanup)};
  overlay.recording_path=recording_path_;
}

bool ProductCanvas::recording_path_press(QPointF position) {
  if (!recording_path_ || !recording_path_->path) return false;
  const auto projection=current_projection();
  const core::RecordingMotionPoint* hit{}; double distance=8;
  for (const auto& point:recording_path_->path->points) {
    if (!point.anchor || point.input.status!=core::RecordingInputStatus::captured) continue;
    const auto view=projection.world_to_view(recording_path_->position(point,true));
    const double d=std::hypot(view.x-position.x(),view.y-position.y());
    if (d<=distance) { distance=d; hit=&point; }
  }
  if (!hit) return false;
  const double seconds=hit->input.microseconds/1000000.; const auto id=hit->input.id;
  const double frame=editor_.timeline.current_frame()+(seconds-recording_path_->seconds)*editor_.timeline.active_timeline().fps;
  if (editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
  (void)editor_.timeline.set_current_frame(static_cast<std::int32_t>(std::round(frame)));
  status_changed_(QStringLiteral("Recorded Cursor · Source %1 s · Sample %2").arg(seconds,0,'f',6).arg(id));
  submit_scene(); changed_(); return true;
}

}  // namespace vecto::ui::windows
