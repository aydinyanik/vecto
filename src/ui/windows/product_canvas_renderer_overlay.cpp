#include "vecto/core/spline_3d.hpp"
#include "product_canvas.hpp"
#include "vecto/core/interaction_trace.hpp"
#include "lens_flare_canvas.hpp"
#include "fx_stage_preview.hpp"
#include "vignette_canvas_guides.hpp"
#include <cstdio>
#include "coordinate_mode_row.hpp"
#include "vecto/core/envelope_coordinates.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/pencil_commands.hpp"
#include "vecto/core/perspective_commands.hpp"
#include "vecto/core/point_tag_commands.hpp"
#include "vecto/core/tool_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

namespace vecto::ui::windows {

void ProductCanvas::submit_scene(QJsonObject* section_timings, bool interaction) {
  // A Shift+Alt line redraw shows only its finished result (redraw_paint_line).
  if (hold_scene_submits_) return;
  vecto::core::interaction_trace("SUBMIT", "interaction=%d quality=%d", int(interaction),
      int(editor_.frame.scene().quality));
  const bool filament_trace=qEnvironmentVariableIsSet("VECTO_FILAMENT_LATENCY_TRACE");
  QElapsedTimer setup_timer;if(filament_trace)setup_timer.start();
  sync_camera_navigation_document();
  (void)sync_paint_rest_pose();  // re-evaluates before this submission when it changes
  NativeCanvasGeometry::synchronize(*this);
  // Explicit submissions also consume a pending resize: no path may render the
  // new projection into the old extent, or leave a duplicate timer frame behind.
  resize_commit_timer_.stop();
  if (!pending_resize_extent_.empty() && presenter_.healthy()) {
    const auto extent = std::exchange(pending_resize_extent_, application::PhysicalSize{});
    if (!presenter_.commit_resize(extent, true)) { report_failure(); return; }
    update_overlays(nullptr, false);
  }
  core::PlaybackForeground foreground;
  if (interaction) {
    foreground_submit_.restart(); heap_trim_pending_ = true;
    playback_cache_settle_.setRemainingTime(100);
  }
  // Interactive frames (not playback): background cache jobs settle after this one ends.
  const std::shared_ptr<void> settle(nullptr, [interactive = interaction && !editor_.timeline.playing()](void*) {
    if (interactive) core::PlaybackCache::instance().note_interaction();
  });
  // Property previews and their commit/cancel paths all submit through here.
  if (text_editor_)
    text_editor_->set_selection_highlight_visible(!editor_.session.transaction_active());
  // Diagnostic-only, process-stable switch for a same-binary completion A/B.
  static const bool post_slot_completion_enabled =
      qEnvironmentVariable("VECTO_DISABLE_MOTION_PATH_POST_SLOT_COMPLETION") != QStringLiteral("1");
  if(filament_trace)std::fprintf(stderr,"Filament canvas stage=canvas_submit_setup ms=%.3f\n",setup_timer.nsecsElapsed()/1e6);
  QElapsedTimer section_timer;
  if (section_timings || filament_trace) section_timer.start();
  const auto section = [&](const char* name) {
    if (!section_timings && !filament_trace) return;
    const double elapsed=section_timer.nsecsElapsed()/1e6;
    if(section_timings)section_timings->insert(QString::fromLatin1(name),elapsed);
    if(filament_trace)std::fprintf(stderr,"Filament canvas stage=%s ms=%.3f\n",name,elapsed);
    section_timer.restart();
  };
  if (!pen_gesture_active_ && pen_hover_view_ &&
      pen_hover_document_revision_ != editor_.session.document().mutation_revision())
    pen_hover_view_.reset();
  const auto projection = current_projection();
  if (zoomChanged) zoomChanged(projection.scale * projection.device_scale);
  // Keep geometry-quality and playback cache keys stable during a layout drag.
  // Empty playback view releases any old image-only hit; exact view/quality and
  // background cache filling resume after the final extent has settled.
  const bool resizing = resize_settle_timer_.isActive();
  if (!resizing) {
    applied_evaluation_view_scale_ = projection.scale * projection.device_scale;
    editor_.evaluation.set_evaluation_view_scale(applied_evaluation_view_scale_);
  }
  section("canvas_submit_view");
  auto particle_view=particle_viewport_;particle_view.editing=editor_.session.transaction_active();
  particle_view.playback=editor_.timeline.playing();presenter_.set_particle_viewport(particle_view);
  auto overlay = current_renderer_overlay();
  if (fx_stage_preview) fx_stage_preview->prepare(overlay);
  editor_.evaluation.set_playback_view(resizing ? std::string{} :
      presenter_.playback_view(camera_, width(), height(), devicePixelRatioF(), overlay ? &*overlay : nullptr));
  // After the view's own evaluations above: their published frames are the one shown here, so
  // their queued adoptions must not submit again (each submission would evaluate and repeat).
  submitted_frame_generation_ = editor_.evaluation.frame_generation();
  section("canvas_submit_overlay_build");
  {
    MotionPathUiStageScope wait_stage("canvas.present_slot_wait");
    // Playback trades a frame of latency for overlapping CPU and GPU work.
    presenter_.set_playback_pacing(editor_.timeline.playing());
    if (presenter_.healthy() && !presenter_.wait_for_present_slot()) {
      report_failure();
      return;
    }
  }
  section("canvas_submit_present_wait");
  // The worker can publish while the UI waits for a presentation slot. Use that
  // result in this frame instead of presenting the older overlay first. Reuse
  // capture validation and generation-checked polling without waiting for work.
  const bool post_slot_completion_attempted = post_slot_completion_enabled &&
      overlay && motion_path_job_.busy() && motion_path_job_.ready();
  if (post_slot_completion_attempted) {
    overlay->motion_paths.clear();
    overlay->motion_path_pivots.clear();
    append_motion_paths(*overlay);
  }
  section("canvas_submit_motion_path_completion");
  if (section_timings)
    section_timings->insert("post_slot_completion_attempted", post_slot_completion_attempted);
  MotionPathUiStageScope present_stage("canvas.presenter_submit");
  // Frames published by playback workers used their own decoders. Hand the shown
  // video samples to each clip's interactive decoder, so the first paused frame
  // resolves exactly instead of presenting a stale held preview.
  for (const auto& image : editor_.session.document().raster.images()) {
    if (!image.video || !image.video_source) continue;
    const auto key = core::image_content_key(image);
    for (const auto& item : editor_.frame.scene().items) {
      if (item.image_key != key || !item.image_pixels || item.image_pending) continue;
      if (item.video_retime) image.video_source->adopt(item.video_retime->next);
      image.video_source->adopt(item.image_pixels);
    }
  }
  const auto observed_sequence = motion_path_present_observer ? presenter_.metrics().frames_presented : 0;
  const auto& prepared_scene=presented_scene();section("canvas_submit_scene_prepare");
  if (!presenter_.submit(prepared_scene, camera_, width(), height(),
                         devicePixelRatioF(), overlay)) report_failure();
  else {
    schedule_paint_refine();
    // Pieces of 3-D artwork drawn without their camera's lens distortion (a perspective or uneven view of
    // them; the renderer counts them, TRACK-004): said once until a frame draws the lens fully again.
    if (const auto& drawn = presenter_.metrics(); drawn.camera_lens_fallbacks && !lens_fallback_reported_) {
      lens_fallback_reported_ = true;
      status_changed_(QStringLiteral("Some 3D artwork is drawn without its camera's lens distortion here: it is seen through a perspective or uneven transform"));
    } else if (drawn.camera_lens_layers && !drawn.camera_lens_fallbacks) lens_fallback_reported_ = false;
    field_heat_map_delivered_ = overlay ? overlay->field_heat_map : nullptr;
    last_submitted_overlay_ = std::move(overlay);
    if (motion_path_present_observer && last_submitted_overlay_ &&
        presenter_.metrics().frames_presented > observed_sequence)
      motion_path_present_observer(presenter_.metrics().frames_presented, *last_submitted_overlay_);
  }
  section("canvas_submit_present");
}

void ProductCanvas::submit_playback_tick() {
  // Playback posts each frame's evaluation and adopt_published_frame() presents it when it is
  // published. Until then the canvas already shows the newest published frame: presenting it
  // again on the tick doubled every played frame's canvas work. 3D Layer scenes still submit
  // on every tick for their GPU replays.
  if (editor_.timeline.playing() && editor_.evaluation.frame_generation() == submitted_frame_generation_ &&
      !editor_.frame.scene().layers_3d)
    return;
  submit_scene();
}

std::optional<renderer::CanvasOverlay> ProductCanvas::current_renderer_overlay() const {
  if (dimension_tool_) return dimension_overlay();
  if (pixel_selection_tool_active_ || fill_tool_active_ || pixel_move_active() || pixel_transform_active()) return base_canvas_overlay();
  // The 3D gizmo replaces the 2D handles, except over a 3D Spline: its points stay visible under the gizmo.
  const bool point_gizmo = spline_3d_point_move_context().has_value();
  if (camera_navigation_mode_!=CameraNavigationMode::edit || (spatial_move_layout() && !marquee_active_ && !point_gizmo)) return base_canvas_overlay();
  if (const auto graph = graph_canvas_overlay()) return graph;
  if (auto mask = mask_feather_overlay()) return mask;
  if (auto guide = vignette_canvas_guides(editor_)) { auto overlay = base_canvas_overlay(); overlay.vignette = std::move(guide); return overlay; }
  { auto overlay = base_canvas_overlay(); if (append_freeform_overlay(overlay)) return overlay; }
  if (shape_builder_tool_active_ && shape_builder_plan_) {
    auto overlay = base_canvas_overlay();
    overlay.show_shape_builder = true;
    overlay.shape_builder_mode = shape_builder_mode_;
    overlay.shape_builder_subtracting = shape_builder_subtracting_;
    for (const auto key : shape_builder_selected_) {
      const auto found = std::ranges::find(shape_builder_plan_->regions, key,
                                           &core::ShapeBuilderRegion::key);
      if (found != shape_builder_plan_->regions.end())
        overlay.shape_builder_regions.push_back({found->geometry, true});
    }
    if (const auto* hovered = shape_builder_hovered_region(); hovered &&
        std::ranges::find(shape_builder_selected_, hovered->key) ==
            shape_builder_selected_.end())
      overlay.shape_builder_regions.push_back({hovered->geometry, false});
    return overlay;
  }
#include "product_canvas_path_nodes.inc"
  if (text_frame_active_ || marquee_active_) {
    const QPointF first = text_frame_active_ ? text_frame_start_ : marquee_start_;
    const QPointF last = text_frame_active_ ? text_frame_end_ : marquee_end_;
    const QRectF bounds(first, last);
    const auto normalized = bounds.normalized();
    const auto projection = current_projection();
    const std::array<QPointF, 4> corners{{normalized.topLeft(), normalized.topRight(),
                                         normalized.bottomRight(), normalized.bottomLeft()}};
    auto overlay = base_canvas_overlay();
    overlay.show_marquee = true;
    overlay.marquee_dashed = marquee_active_ && last.x() < first.x();
    for (std::size_t index = 0; index < corners.size(); ++index) {
      overlay.world_quad[index] = projection.view_to_world(
          {corners[index].x(), corners[index].y()});
    }
    if (text_frame_active_ && editor_.perspective.drawing_plane()) {
      const auto a = editor_.perspective.drawing_local_point(projection.view_to_world({first.x(), first.y()}));
      const auto b = editor_.perspective.drawing_local_point(projection.view_to_world({last.x(), last.y()}));
      const auto mapping = core::perspective_plane_mapping(editor_.session.displayed_document(), *editor_.perspective.drawing_plane());
      if (a && b && mapping) {
        const std::array<core::Point, 4> local{{*a, {b->x, a->y}, *b, {a->x, b->y}}};
        for (std::size_t i = 0; i < local.size(); ++i)
          if (const auto point = mapping->plane_to_world.map(local[i])) overlay.world_quad[i] = *point;
      }
    }
    if (marquee_active_) (void)append_path_nodes(overlay);
    return overlay;
  }
  if (gradient_sampling_ && !gradient_sampling_->world_points.empty()) {
    auto overlay = base_canvas_overlay();
    overlay.show_gradient_sample_stroke = true;
    overlay.gradient_sample_stroke = gradient_sampling_->world_points;
    return overlay;
  }
  if (stroke_width_tool_active_) {
    auto overlay = base_canvas_overlay();
    (void)append_stroke_width_overlay(overlay);
    return overlay;
  }
  // Ordinary transform refreshes do not need a second motion-path request for
  // the path-editing branch. Build its base overlay only when it can be returned.
  if (node_tool_active_ || corner_tool_active_ || pen_tool_active_ || pencil_tool_active_ ||
      pattern_selection_preview_ || editor_.point_tags.active_point_selection_tag() || pencil_gesture_active_ ||
      !pencil_cleanup_preview_.empty()) {
    auto path_overlay = base_canvas_overlay();
    if (pencil_gesture_active_ && !pencil_preview_world_.empty()) {
      path_overlay.pencil_preview = renderer::PencilPreviewOverlay{
          pencil_preview_world_, pencil_gesture_close_path_};
      if (blob_brush_tool_active_) {
        path_overlay.pencil_preview->brush = editor_.pencil.blob_brush_preview();
        path_overlay.pencil_preview->blob_width = blob_brush_.size;
        path_overlay.pencil_preview->blob_color = blob_brush_erasing_
            ? core::Color{232, 104, 116, 150} : blob_brush_.color;
      } else if (!knife_tool_active_) {
        path_overlay.pencil_preview->brush = editor_.pencil.drawing_brush_preview();
      }
      path_overlay.pencil_preview->projected_path = editor_.pencil.pencil_projected_preview();
      if (pencil_stabilizing() &&
          pencil_stabilizer_mode_ == PencilStabilizerMode::rope &&
          pencil_lazy_radius_ > 0.0)
        path_overlay.pencil_preview->rope_pointer = core::transform_point(
            pencil_view_to_world_, pencil_pointer_view_);
    }
    bool has_path_nodes = append_path_nodes(path_overlay) || path_overlay.show_path_nodes;
    path_overlay.pencil_cleanup_preview.insert(path_overlay.pencil_cleanup_preview.end(),
        pencil_cleanup_preview_.begin(), pencil_cleanup_preview_.end());
    path_overlay.pencil_cleanup_originals = pencil_cleanup_preview_owners_;
    if (!pencil_cleanup_preview_.empty()) {
      path_overlay.show_path_nodes = false;
      path_overlay.path_nodes.clear();
      has_path_nodes = false;
    }
    if (has_path_nodes || path_overlay.pencil_preview ||
        !path_overlay.pencil_cleanup_preview.empty()) return path_overlay;
  }
  const auto* bend = editor_.session.selection().primary
      ? editor_.session.displayed_document().find_bend(*editor_.session.selection().primary) : nullptr;
  const auto* primitive = editor_.session.selection().primary
      ? editor_.session.displayed_document().find_primitive(*editor_.session.selection().primary) : nullptr;
  const auto* selected_generate = editor_.session.selection().primary
      ? editor_.session.document().find_generate_modifier(*editor_.session.selection().primary) : nullptr;
  const auto* cloner = editor_.session.selection().primary
      ? point_distribution_intent(editor_.session.displayed_document(),*editor_.session.selection().primary) : nullptr;
  const auto* extrude = selected_generate &&
      selected_generate->kind == core::GenerateModifierKind::extrude
          ? selected_generate : nullptr;
  const auto* field = editor_.session.selection().primary
      ? editor_.session.displayed_document().find_field(*editor_.session.selection().primary) : nullptr;
  const auto* selected_cloud = editor_.session.selection().primary
      ? editor_.session.document().find_point_cloud(*editor_.session.selection().primary) : nullptr;
  // A shape still being drawn has no usable handles: they appear on release.
  if (primitive_press_view_) return base_canvas_overlay();
  const bool transform_box = !node_tool_active_ && !corner_tool_active_ &&
      !pen_tool_active_ && !pencil_tool_active_ && !gradient_tool_active_ &&
      !artistic_text_tool_active_ &&
      !shape_builder_tool_active_ && !point_cloud_tool_active_ && !paint_field_tool_active_ &&
      !blend_tool_active_ &&
      (editor_.tools.widget_mode() == core::CanvasWidgetMode::transform_box || selection_transform_.multiple());
  // A Spline Warp follows its Curve and an Along Curve Wave follows each contour:
  // neither uses its cage, so neither shows the cage or parameter handles.
  const bool cageless_deformer = bend && (bend->kind == core::DeformerKind::spline ||
      (bend->kind == core::DeformerKind::wave &&
       bend->space_mode == core::DeformerSpaceMode::along_curve));
  const bool deformer_parameters = bend && !cageless_deformer &&
      editor_.tools.widget_mode() == core::CanvasWidgetMode::parameter_widgets;
  const auto effect_layout = effect_handle_layout();
  const bool effect_parameters = effect_layout.count != 0 || effect_layout.transform_box;
  // A selected Rasterize node shows its fills' gradient handles, not its object's own handles.
  const bool rasterize = rasterize_member_selected();
  const bool primitive_parameters = !effect_parameters && !rasterize && primitive && editor_.session.selection().ordered.size() == 1 &&
      editor_.tools.widget_mode() == core::CanvasWidgetMode::parameter_widgets;
  const bool cloner_parameters = cloner && !rasterize && editor_.session.selection().ordered.size() == 1 &&
      editor_.tools.widget_mode() == core::CanvasWidgetMode::parameter_widgets;
  const bool extrude_parameters = extrude && editor_.session.selection().ordered.size() == 1 &&
      !editor_.session.document().effective_lock(extrude->id, core::LockScope::transform) &&
      editor_.tools.widget_mode() == core::CanvasWidgetMode::parameter_widgets;
  const bool field_parameters = field && editor_.session.selection().ordered.size() == 1 &&
      field->kind != core::FieldKind::selection_set &&
      field->kind != core::FieldKind::index && field->kind != core::FieldKind::time && field->kind != core::FieldKind::sound &&
      field->kind != core::FieldKind::point && field->kind != core::FieldKind::particle_property &&
      field->kind != core::FieldKind::object && field->kind != core::FieldKind::curvature &&
      field->kind != core::FieldKind::data_source &&
      editor_.tools.widget_mode() == core::CanvasWidgetMode::parameter_widgets;
  const bool gradient_geometry = editor_.session.selection().primary && (rasterize ||
      editor_.session.document().find_path(*editor_.session.selection().primary) ||
       editor_.session.document().find_primitive(*editor_.session.selection().primary));
  const bool path_gradient_parameters =
      editor_.session.selection().ordered.size() == 1 && find_selected_item() != nullptr &&
      (gradient_tool_active_ || (!effect_parameters &&
       !primitive_parameters && gradient_geometry &&
       editor_.tools.widget_mode() == core::CanvasWidgetMode::parameter_widgets));
  if (!transform_box && !deformer_parameters &&
      !primitive_parameters && !cloner_parameters && !extrude_parameters &&
      !field_parameters && !effect_parameters && !path_gradient_parameters && !maze_handle_layout().visible)
    return base_canvas_overlay();
  if (const auto maze=maze_handle_layout(); maze.visible && !transform_box) {
    auto overlay=base_canvas_overlay();
    overlay.show_maze_handles=true;
    overlay.maze_handles=maze.world;
    overlay.maze_openings=maze.resolved;
    overlay.maze_hovered_handle=hovered_handle_==TransformHandle::maze_start?1:
        hovered_handle_==TransformHandle::maze_end?2:0;
    return overlay;
  }
  if (transform_box) if (const auto origin = origin_circle()) {
    auto overlay = base_canvas_overlay();
    overlay.show_handles = true;
    overlay.origin_circle = true;
    overlay.origin_circle_scale = editor_.tools.canvas_resize_mode() == core::CanvasResizeMode::transform;
    overlay.world_pivot = *origin;
    overlay.hovered_handle = hovered_handle_ ? static_cast<std::int16_t>(*hovered_handle_) : -1;
    // The circle's world-space envelope also feeds retained damage. Existing
    // handle padding covers the 24px stem and its rotation knob at any DPI.
    const double radius = renderer::kOriginCircleRadius / current_projection().scale;
    overlay.world_quad = {{{origin->x-radius, origin->y-radius},
        {origin->x+radius, origin->y-radius}, {origin->x+radius, origin->y+radius},
        {origin->x-radius, origin->y+radius}}};
    return overlay;
  }
  const auto selected_geometry = find_selected_geometry();
  core::Rect collective{};
  bool has_collective{};
  const auto roots = editor_.session.document().hierarchy_roots(editor_.session.selection().ordered);
  for (const auto& draw : editor_.frame.scene().items) {
    bool selected_subtree = std::ranges::find(roots, draw.owner) != roots.end();
    auto ancestor = editor_.session.document().parent_of(draw.owner);
    while (!selected_subtree && ancestor) {
      selected_subtree = std::ranges::find(roots, *ancestor) != roots.end();
      ancestor = editor_.session.document().parent_of(*ancestor);
    }
    if (!selected_subtree) continue;
    collective = has_collective ? core::united(collective, draw.transformed_bounds)
                                : draw.transformed_bounds;
    has_collective = true;
  }
  if (!has_collective) for (const auto& draw : editor_.frame.scene().items) {
    if (draw.source.text().empty() ||
        std::ranges::find(roots, draw.source) == roots.end()) continue;
    collective = has_collective ? core::united(collective, draw.transformed_bounds)
                                : draw.transformed_bounds;
    has_collective = true;
  }
  include_empty_parent_selection_bounds(roots, collective, has_collective);
  if (selected_cloud) {
    const auto cloud_world = editor_.session.document().world_matrix(selected_cloud->id);
    if (cloud_world) {
      if (selected_cloud->points.empty()) {
        const auto origin = core::transform_point(*cloud_world, {});
        collective = {origin.x - 0.5, origin.y - 0.5, 1.0, 1.0};
        has_collective = true;
      } else {
        for (const auto& point : selected_cloud->points) {
          const auto world_point = core::transform_point(*cloud_world, point.position);
          const core::Rect point_bounds{world_point.x - 0.5, world_point.y - 0.5, 1.0, 1.0};
          collective = has_collective ? core::united(collective, point_bounds)
                                      : point_bounds;
          has_collective = true;
        }
      }
    }
  }
  const auto bend_world = bend ? editor_.session.displayed_document().world_matrix(bend->id)
                               : std::optional<core::AffineTransform>{};
  const auto primitive_world = primitive ? editor_.session.displayed_document().world_matrix(primitive->id)
                                         : std::optional<core::AffineTransform>{};
  const auto cloner_world = cloner ? editor_.session.displayed_document().world_matrix(*editor_.session.selection().primary)
                                   : std::optional<core::AffineTransform>{};
  const auto field_world = field ? editor_.session.displayed_document().world_matrix(field->id)
                                 : std::optional<core::AffineTransform>{};
  const auto extrude_layout = extrude ? extrude_handle_layout() : ExtrudeHandleLayout{};
  if (!selected_geometry && !has_collective && !bend_world &&
      !primitive_world && !cloner_world && !extrude_layout.visible && !field_world)
    return base_canvas_overlay();
  const auto primitive_layout = primitive ? primitive_handle_layout(*primitive)
                                          : PrimitiveHandleLayout{};
  const auto field_layout = field ? field_handle_layout() : FieldHandleLayout{};
  const auto bounds = bend && bend_world
      ? core::transformed_bounds({0.0, 0.0, bend->width, bend->height}, *bend_world)
      : has_collective ? collective
      : selected_geometry ? core::transformed_bounds(selected_geometry->local_bounds,
                                                     selected_geometry->world_matrix)
      : primitive_world ? core::transformed_bounds(primitive_layout.local_bounds,
                                                   *primitive_world)
      : field_world ? core::transformed_bounds(field_layout.local_bounds, *field_world)
      : extrude_layout.visible ? core::united(
          {extrude_layout.world_center.x - 0.5, extrude_layout.world_center.y - 0.5, 1.0, 1.0},
          {extrude_layout.world_handle.x - 0.5, extrude_layout.world_handle.y - 0.5, 1.0, 1.0})
      : core::transformed_bounds({-0.5, -0.5, 1.0, 1.0}, *cloner_world);
  auto overlay = base_canvas_overlay();
  overlay.hovered_handle = hovered_handle_
      ? static_cast<std::int16_t>(*hovered_handle_) : static_cast<std::int16_t>(-1);
  overlay.world_quad = {{{bounds.x, bounds.y},
                         {bounds.x + bounds.width, bounds.y},
                         {bounds.x + bounds.width, bounds.y + bounds.height},
                         {bounds.x, bounds.y + bounds.height}}};
  if (extrude_parameters && extrude_layout.visible) {
    overlay.show_extrude_handles = true;
    overlay.extrude_hovered = hovered_handle_ &&
        *hovered_handle_ == TransformHandle::extrude_vector;
    overlay.extrude_center = extrude_layout.world_center;
    overlay.extrude_handle = extrude_layout.world_handle;
    return overlay;
  }
  if (field_parameters && field_world) {
    overlay.show_field_handles = true;
    overlay.field_locked = editor_.session.document().effective_lock(
        field->id, core::LockScope::transform);
    overlay.field_origin = field_layout.origin;
    overlay.field_rotation_anchor = field_layout.rotation_anchor;
    overlay.field_guides = field_layout.guides;
    overlay.field_handle_count = static_cast<std::uint8_t>(field_layout.count);
    for (std::size_t index = 0; index < field_layout.count; ++index) {
      constexpr std::array symbols{HandleSymbol::none, HandleSymbol::rotation,
          HandleSymbol::width, HandleSymbol::height, HandleSymbol::radius, HandleSymbol::size_xy, HandleSymbol::height};
      overlay.field_symbols[index] = symbols[static_cast<std::size_t>(field_layout.kinds[index])];
      overlay.field_handles[index] = field_layout.controls[index];
      overlay.field_handle_square[index] = field_layout.square[index];
      const TransformHandle handle = field_layout.kinds[index] == FieldCanvasHandle::position
          ? TransformHandle::field_position
          : field_layout.kinds[index] == FieldCanvasHandle::rotation
              ? TransformHandle::field_rotation
              : field_layout.kinds[index] == FieldCanvasHandle::width
                  ? TransformHandle::field_width
                  : field_layout.kinds[index] == FieldCanvasHandle::height
                      ? TransformHandle::field_height
                      : field_layout.kinds[index] == FieldCanvasHandle::radius
                          ? TransformHandle::field_radius
                          : field_layout.kinds[index] == FieldCanvasHandle::depth
                              ? TransformHandle::field_depth : TransformHandle::field_size;
      if (hovered_handle_ && *hovered_handle_ == handle)
        overlay.field_hovered_handle = static_cast<std::uint8_t>(index + 1);
    }
    return overlay;
  }
  if (path_gradient_parameters && selected_geometry) {
    const auto selected = *editor_.session.selection().primary;
    const auto& gradient_items = gradient_draw_items();
    const auto selected_draw = std::ranges::find_if(
        gradient_items, [selected](const core::DrawItem& item) {
          return item.owner == selected || item.source == selected;
        });
    if (selected_draw == gradient_items.end())
      return base_canvas_overlay();
    const auto* material_gradient = material_gradient_entry(*selected_draw);
    if (material_gradient) {
      const auto material_inverse = core::inverse(material_gradient->material.mapping_transform);
      if (material_inverse) {
        const auto source_to_world = [&](core::Point source) {
          if (material_gradient->material.type != core::FillMaterialType::noise &&
              material_gradient->material.mapping_space == core::MappingSpace::world)
            return core::Point{source.x, -source.y};
          const auto& mapped = material_gradient->mapping_bounds;
          core::Point local{mapped.x + source.x * mapped.width,
              mapped.y + (1.0 - source.y) * mapped.height};
          if (material_gradient->material.type == core::FillMaterialType::noise) {
            const auto inverse = core::inverse(core::scalar_noise_mapping_transform(
                material_gradient->material.noise.mapping,mapped,material_gradient->mapping_world));
            if (inverse) local = core::transform_point(*inverse,source);
          }
          const auto flat = core::transform_point(material_gradient->mapping_world, local);
          if (const auto plane = core::perspective_ancestor(editor_.session.displayed_document(), selected, core::PerspectiveRole::plane))
            if (const auto mapping = core::perspective_plane_mapping(editor_.session.displayed_document(), *plane))
              return mapping->source_world_to_world.map(flat).value_or(flat);
          return flat;
        };
        overlay.show_material_gradient = true;
        overlay.material_gradient_move_origin =
            material_gradient->material.type != core::FillMaterialType::linear_gradient;
        if (hovered_material_gradient_handle_)
          overlay.material_gradient_hovered_handle = static_cast<std::uint8_t>(
              *hovered_material_gradient_handle_) + 1U;
        overlay.material_gradient_origin = source_to_world(
            core::transform_point(*material_inverse, {0.0, 0.0}));
        overlay.material_gradient_axis = source_to_world(
            core::transform_point(*material_inverse, {1.0, 0.0}));
        if (!material_gradient->material.stops.empty()) {
          const auto [first, last] = std::minmax_element(
              material_gradient->material.stops.begin(),
              material_gradient->material.stops.end(),
              [](const auto& left, const auto& right) {
                return left.offset != right.offset ? left.offset < right.offset
                                                   : left.id.text() < right.id.text();
              });
          overlay.material_gradient_stops.push_back(
              {first->id, overlay.material_gradient_origin, first->color, true});
          overlay.material_gradient_stops.push_back(
              {last->id, overlay.material_gradient_axis, last->color, true});
        }
        return overlay;
      }
    }
    if (gradient_tool_active_) return overlay;
    const core::EvaluatedAppearanceEntry* gradient{};
    for (const auto& entry : selected_draw->appearance_program) {
      if (entry.path_length_material && entry.path_length_table) { gradient = &entry; break; }
    }
    if (!gradient) for (const auto& style : selected_draw->style_program) {
      for (const auto& entry : style.entries) {
        if (entry.path_length_material && entry.path_length_table) {
          gradient = &entry; break;
        }
      }
      if (gradient) break;
    }
    if (gradient && !gradient->path_length_table->contours.empty()) {
      const auto& material = *gradient->path_length_material;
      overlay.show_path_gradient = true;
      const auto& first_contour = gradient->path_length_table->contours.front();
      overlay.path_gradient_closed = first_contour.closed;
      overlay.path_gradient_seam = core::transform_point(
          selected_draw->world_matrix,
          geometry::path_coordinate_at(*gradient->path_length_table, 0, 0.0).point);
      for (const auto& stop : material.stops) {
        const double u = material.reverse ? 1.0 - stop.offset : stop.offset;
        const auto coordinate = geometry::path_coordinate_at(
            *gradient->path_length_table, 0, u);
        overlay.path_gradient_stops.push_back({
            stop.id, core::transform_point(selected_draw->world_matrix, coordinate.point),
            stop.color, stop.offset == 0.0 || stop.offset == 1.0});
      }
    }
  }
  overlay.show_handles = transform_box;
  if (const auto quad = selection_transform_.quad()) overlay.world_quad = *quad;
  overlay.resize_handles_disabled = overlay.show_handles &&
      (!shape_resize_warning(editor_.session.document()).isEmpty() ||
       !layer_handle_refusal(TransformHandle::north).isEmpty());
  if (selection_transform_.multiple()) overlay.world_pivot = {(overlay.world_quad[0].x + overlay.world_quad[2].x)*.5, (overlay.world_quad[0].y + overlay.world_quad[2].y)*.5};
  if (overlay.show_handles && editor_.session.selection().primary && !selection_transform_.multiple()) {
    const auto id = *editor_.session.selection().primary;
    const auto& displayed = editor_.session.displayed_document();
    const auto* transform = displayed.transform_of(id);
    const auto world = displayed.world_matrix(id);
    if (transform && world) {
      overlay.world_pivot = core::transform_point(*world, transform->origin);
    }
  }
  if (primitive_parameters && primitive_world) {
    const auto& layout = primitive_layout;
    const auto& source_world = *primitive_world;
    const auto source = primitive->id;
    const auto to_evaluated_world = [&](core::Point local) {
      return map_parameter_point_to_world(source, local).value_or(
          core::transform_point(source_world, local));
    };
    overlay.show_primitive_handles = true;
    overlay.primitive_handle_center = to_evaluated_world({});
    overlay.primitive_handle_count = static_cast<std::uint8_t>(layout.count);
    overlay.primitive_symbols = primitive_handle_symbols(primitive->kind);
    for (std::size_t index = 0; index < layout.count; ++index)
      overlay.primitive_handles[index] = to_evaluated_world(layout.local_points[index]);
  }
  if (cloner_parameters && cloner_world) {
    overlay.show_cloner_handles = true;
    overlay.cloner_radial = cloner->cloner_distribution == core::ClonerDistribution::radial;
    overlay.cloner_center = core::transform_point(*cloner_world, {});
    overlay.cloner_handle_count = static_cast<std::uint8_t>(point_distribution_handles(*cloner).count);
    overlay.cloner_symbols = cloner_handle_symbols(*cloner);
    overlay.cloner_handles = point_distribution_world_handles(*cloner,*cloner_world,current_projection().scale);
    if (cloner->cloner_show_reference) {
      const auto reference = cloner->cloner_distribution == core::ClonerDistribution::path
          ? cloner->cloner_path_reference
          : cloner->cloner_distribution == core::ClonerDistribution::point_cloud
              ? cloner->cloner_point_cloud_reference
              : cloner->cloner_distribution == core::ClonerDistribution::grid && cloner->cloner_area_shape == core::ClonerAreaShape::reference
                  ? cloner->cloner_area_reference : std::nullopt;
      const auto* reference_path = reference ? editor_.session.document().find_path(*reference) : nullptr;
      const auto reference_world = reference ? editor_.session.document().world_matrix(*reference) : std::nullopt;
      if (reference_path && reference_world) for (const auto& contour : reference_path->contours) {
        for (const auto& anchor : contour.anchors)
          overlay.cloner_reference_points.push_back(
              core::transform_point(*reference_world, anchor.position));
        if (contour.closed && !contour.anchors.empty())
          overlay.cloner_reference_points.push_back(
              core::transform_point(*reference_world, contour.anchors.front().position));
      }
    }
  }
  if (effect_parameters) {
    overlay.show_effect_handles = effect_layout.count != 0;
    overlay.effect_is_shadow = effect_layout.shadow;
    overlay.effect_is_center = effect_layout.center;
    overlay.effect_has_radius = effect_layout.effect.type == core::EffectType::swirl;
    if (overlay.effect_has_radius) {
      const auto& source = effect_layout.source_bounds; const auto& swirl = effect_layout.effect.swirl;
      overlay.effect_radius_y = core::transform_point(effect_layout.owner_to_world,
          {source.x + source.width*.5 + swirl.center_x, source.y + source.height*.5 + swirl.center_y + swirl.distance});
      overlay.effect_hovered_handle = hovered_handle_ == TransformHandle::effect_offset ? 1 :
          hovered_handle_ == TransformHandle::effect_radius ? 2 : hovered_handle_ == TransformHandle::effect_strength ? 3 : 0;
    }
    overlay.effect_is_projected = effect_layout.projected;
    overlay.effect_projected_silhouette = effect_layout.effect.projected_silhouette;
    overlay.effect_is_transition = effect_layout.transition;
    overlay.effect_is_corner_pin = effect_layout.corner_pin;
    // A graph-driven pin without a Surface Pin is read-only: hollow handles, no hover.
    overlay.effect_handles_read_only = (effect_layout.corner_pin_graph && !surface_pin_corner_drag(effect_layout)) ||
        !layer_handle_refusal(TransformHandle::effect_offset).isEmpty();
    if (effect_layout.corner_pin && !overlay.effect_handles_read_only && hovered_handle_ && is_corner_pin_handle(*hovered_handle_))
      overlay.effect_hovered_handle = static_cast<std::uint8_t>(
          static_cast<unsigned>(*hovered_handle_) - static_cast<unsigned>(TransformHandle::corner_pin_0) + 1);
#include "product_canvas_transition_overlay.inc"
    if (effect_layout.effect.type == core::EffectType::spectral_refraction) spectral_handle_overlay(overlay);
    if (effect_layout.effect.type == core::EffectType::lens_flare && effect_layout.count == 3)
      if (const auto* flare = selected_lens_flare(effect_layout.effect.id)) {
        const auto guide = lens_flare_canvas_layout(*flare, effect_layout.effect.lens_flare,
                                                    selected_lens_flare_light(effect_layout.effect.id),
                                                    lens_flare_guide_spots(effect_layout.effect.id, *flare));
        overlay.effect_is_lens_flare = true;
        overlay.effect_axis = guide.axis;
        for (const auto& marker : guide.markers) overlay.effect_markers.push_back(marker.second);
        if (flare->spots) append_lens_flare_spots(overlay, effect_layout.effect.id, *flare);
        overlay.effect_hovered_handle = hovered_handle_ == TransformHandle::effect_offset ? 1
            : hovered_handle_ == TransformHandle::effect_radius ? 2
            : hovered_handle_ == TransformHandle::effect_strength ? 3 : 0;
      }
    overlay.effect_quad = effect_layout.world_quad;
    if (effect_layout.projected && hovered_handle_ && *hovered_handle_ >= TransformHandle::projected_light &&
        *hovered_handle_ <= TransformHandle::projected_rotation)
      overlay.effect_hovered_handle = static_cast<std::uint8_t>(
          static_cast<unsigned>(*hovered_handle_) - static_cast<unsigned>(TransformHandle::projected_light) + 1);
    overlay.effect_anchor = effect_layout.world_anchor;
    overlay.effect_handle_count = static_cast<std::uint8_t>(effect_layout.count);
    for (std::size_t index = 0; index < effect_layout.count; ++index)
      overlay.effect_handles[index] = effect_layout.world_points[index];
  }
  if (bend) {
    overlay.show_bend_handle = deformer_parameters && bend->kind == core::DeformerKind::bend;
    overlay.show_deformer_handles = deformer_parameters && bend->kind != core::DeformerKind::julia &&
        bend->kind != core::DeformerKind::spirograph && bend->kind != core::DeformerKind::stroke_width && bend->kind != core::DeformerKind::spline &&
        bend->kind != core::DeformerKind::grid_snap && bend->kind != core::DeformerKind::inflate &&
        bend->kind != core::DeformerKind::angle_snap && bend->kind != core::DeformerKind::slice_extend;
    overlay.bend_limited = bend->mode == core::BendMode::limited;
    overlay.bend_vertical = bend->axis == core::BendAxis::vertical;
    overlay.bend_start = bend->start;
    overlay.bend_end = bend->end;
    if (bend_world && !cageless_deformer) {
      const std::array<core::Point, 4> corners{{{0.0, 0.0}, {bend->width, 0.0},
          {bend->width, bend->height}, {0.0, bend->height}}};
      for (std::size_t index = 0; index < corners.size(); ++index)
        overlay.world_quad[index] = core::transform_point(*bend_world, corners[index]);
      const double center_x = bend->width * 0.5;
      const double center_y = bend->height * 0.5;
      core::Point primary{bend->width, center_y};
      if (bend->kind == core::DeformerKind::wave) {
        primary = {center_x, center_y - bend->amplitude};
      } else if (bend->kind == core::DeformerKind::twist) {
        const double radius = std::min(bend->width, bend->height) * 0.35;
        const double angle = bend->strength * std::numbers::pi / 180.0;
        primary = {center_x + radius * std::cos(angle),
                   center_y + radius * std::sin(angle)};
      } else if (bend->kind == core::DeformerKind::taper) {
        const double scale = 1.0 + bend->amount * 0.01;
        primary = bend->axis == core::BendAxis::horizontal
            ? core::Point{bend->width, center_y - center_y * scale}
            : core::Point{center_x + center_x * scale, bend->height};
      }
      if (bend->kind == core::DeformerKind::envelope) {
        const auto corners = shown_envelope_corners(editor_, *bend);
        for (std::size_t index = 0; index < 4; ++index)
          overlay.deformer_handles[index] = core::transform_point(*bend_world, corners[index]);
        overlay.deformer_handle_count = 4;
        overlay.deformer_handles_read_only = envelope_handles_read_only(bend->id);
      } else if (bend->kind == core::DeformerKind::grid_warp) {
        const auto count = std::min<std::size_t>(256, bend->grid_knots.size());
        for (std::size_t index = 0; index < count; ++index)
          overlay.deformer_handles[index] = core::transform_point(*bend_world,
              {bend->grid_knots[index].position.x * bend->width,
               bend->grid_knots[index].position.y * bend->height});
        overlay.deformer_handle_count = static_cast<std::uint16_t>(count);
        overlay.deformer_grid_columns = static_cast<std::uint8_t>(bend->grid_columns);
        overlay.deformer_grid_rows = static_cast<std::uint8_t>(bend->grid_rows);
        if (count != 0) {
          const auto selected = std::min(active_deformer_handle_index_, count - 1);
          const auto& knot = bend->grid_knots[selected];
          const core::Point position{knot.position.x * bend->width,
                                     knot.position.y * bend->height};
          const core::Point horizontal{knot.handle_u.x * bend->width,
                                       knot.handle_u.y * bend->height};
          const core::Point vertical{knot.handle_v.x * bend->width,
                                     knot.handle_v.y * bend->height};
          const std::array<core::Point, 4> handles{{
              {position.x - horizontal.x, position.y - horizontal.y},
              {position.x + horizontal.x, position.y + horizontal.y},
              {position.x - vertical.x, position.y - vertical.y},
              {position.x + vertical.x, position.y + vertical.y}}};
          for (const auto handle : handles)
            overlay.deformer_handles[overlay.deformer_handle_count++] =
                core::transform_point(*bend_world, handle);
          overlay.deformer_grid_selected_knot = static_cast<std::uint16_t>(selected);
        }
      } else {
        if (bend->kind == core::DeformerKind::bulge_pinch || bend->kind == core::DeformerKind::circle_inversion)
          primary = {bend->radial_center.x * bend->width,
                     bend->radial_center.y * bend->height};
        else if (bend->kind == core::DeformerKind::mobius)
          primary = {center_x + std::min(bend->width, bend->height) * 0.5 * bend->mobius.coefficients[1].x,
                     center_y + std::min(bend->width, bend->height) * 0.5 * bend->mobius.coefficients[1].y};
        else if (bend->kind == core::DeformerKind::perspective)
          primary = {bend->width * (1.0 + bend->perspective_horizontal * 0.25), center_y};
        else if (bend->kind == core::DeformerKind::noise) {
          if (bend->noise_direction_mode == core::NoiseDirection::normal)
            primary = {center_x, center_y - bend->noise_strength};
          else {
            const double angle = bend->noise_direction * std::numbers::pi / 180.0;
            primary = {center_x + std::cos(angle) * bend->noise_strength,
                       center_y + std::sin(angle) * bend->noise_strength};
          }
        } else if (bend->kind == core::DeformerKind::curl)
          primary = {bend->start * bend->width, center_y};
        overlay.deformer_handles[0] = core::transform_point(*bend_world, primary);
        overlay.deformer_handle_count = 1;
      }
      if (bend->kind == core::DeformerKind::bulge_pinch || bend->kind == core::DeformerKind::circle_inversion) {
        set_pinch_overlay(overlay, *bend, *bend_world);
      } else if (bend->kind == core::DeformerKind::perspective) {
        overlay.deformer_handles[1] = core::transform_point(*bend_world,
            {center_x, bend->height * (1.0 + bend->perspective_vertical * 0.25)});
        overlay.deformer_handle_count = 2;
      } else if (bend->kind == core::DeformerKind::noise) {
        const double normalized = bend->noise.frequency / (bend->noise.frequency + 0.1);
        overlay.deformer_handles[1] = core::transform_point(*bend_world,
            {center_x + bend->width * 0.4 * normalized, 0.0});
        overlay.deformer_handle_count = 2;
      } else if (bend->kind == core::DeformerKind::curl) {
        overlay.deformer_handles[1] = core::transform_point(*bend_world,
            {bend->end * bend->width, center_y});
        overlay.deformer_handle_count = 2;
      } else if (bend->kind == core::DeformerKind::wave) {
        const double normalized_frequency = bend->frequency / (bend->frequency + 4.0);
        overlay.deformer_handles[1] = core::transform_point(*bend_world,
            {center_x + bend->width * 0.4 * normalized_frequency, 0.0});
        overlay.deformer_handle_count = 2;
      }
    }
  }
  if (bend && overlay.show_deformer_handles)
    for (std::size_t index = 0; index < overlay.deformer_handle_count; ++index)
      overlay.deformer_symbols[index] = deformer_handle_symbol(*bend,index);
#include "product_canvas_geometry_overlay.inc"
  (void)apply_transform_box_overlay(overlay);
  return overlay;
}

}  // namespace vecto::ui::windows
