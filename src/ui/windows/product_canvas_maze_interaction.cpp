#include "product_canvas.hpp"
#include "character_edit_state.hpp"
#include "vecto/core/interaction_trace.hpp"
#include "../tablet_input.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/motion_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/text_commands.hpp"
#include "vecto/core/tool_commands.hpp"
#include "hotkey_preferences.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "../system_cursor.hpp"
#include "vecto/core/playback_cache.hpp"
#include <chrono>

namespace vecto::ui::windows {

bool ProductCanvas::begin_maze_handle_drag(TransformHandle handle, QPointF point) {
  if (handle != TransformHandle::maze_start && handle != TransformHandle::maze_end) return false;
  const auto layout = maze_handle_layout();
  if (!layout.visible || !editor_.session.begin_transaction("Maze Endpoint Drag").ok) return true;
  active_handle_ = handle;
  handle_maze_moved_ = false;
  gesture_updates_.begin_gesture();
  handle_start_view_ = point;
  handle_start_projection_ = current_projection();
  handle_start_world_inverse_ = layout.inverse;
  handle_start_pointer_local_ = core::transform_point(layout.inverse,
      handle_start_projection_.view_to_world({point.x(),point.y()}));
  handle_start_generate_ = *editor_.session.displayed_document().find_generate_modifier(*editor_.session.selection().primary);
  // Switching to manual placement preserves the other visible automatic opening.
  auto& maze = handle_start_generate_->maze;
  maze.entrance_x=layout.local[0].x; maze.entrance_y=layout.local[0].y;
  maze.exit_x=layout.local[1].x; maze.exit_y=layout.local[1].y;
  return true;
}

bool ProductCanvas::apply_maze_handle_sample(QPointF point) {
  if (!active_handle_ || !handle_start_generate_ ||
      (*active_handle_ != TransformHandle::maze_start && *active_handle_ != TransformHandle::maze_end)) return false;
  const auto sample = core::transform_point(handle_start_world_inverse_,
      handle_start_projection_.view_to_world({point.x(),point.y()}));
  const auto& maze = handle_start_generate_->maze;
  const bool start = *active_handle_ == TransformHandle::maze_start;
  const double dx=sample.x-handle_start_pointer_local_.x,dy=sample.y-handle_start_pointer_local_.y;
  if (std::hypot(dx,dy)>=1e-9) handle_maze_moved_=true;
  if (!handle_maze_moved_) return true;
  std::vector<core::PropertyEdit> edits{
      {start?"maze.entrance_x":"maze.exit_x",std::clamp((start?maze.entrance_x:maze.exit_x)+dx,-1000000.,1000000.)},
      {start?"maze.entrance_y":"maze.exit_y",std::clamp((start?maze.entrance_y:maze.exit_y)+dy,-1000000.,1000000.)}};
  if (maze.automatic_openings) {
    edits.push_back({"maze.automatic_openings",false});
    edits.push_back({start?"maze.exit_x":"maze.entrance_x",start?maze.exit_x:maze.entrance_x});
    edits.push_back({start?"maze.exit_y":"maze.entrance_y",start?maze.exit_y:maze.entrance_y});
  }
  const auto result = editor_.properties.stream_properties(edits);
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else { submit_scene_and_overlays(); }
  return true;
}

auto ProductCanvas::maze_handle_layout() const -> MazeHandleLayout {
MazeHandleLayout layout;
if (!editor_.session.selection().primary || editor_.session.selection().ordered.size() != 1 ||
editor_.tools.widget_mode() != core::CanvasWidgetMode::parameter_widgets) return layout;
const auto id = *editor_.session.selection().primary;
const auto& document = editor_.session.displayed_document();
const auto* generate = document.find_generate_modifier(id);
const auto world = document.world_matrix(id);
const auto inverse = world ? core::inverse(*world) : std::nullopt;
if (!generate || generate->kind != core::GenerateModifierKind::maze || !inverse ||
!generate->enabled || !canvas_visible(document, id) ||
document.effective_lock(id, core::LockScope::transform)) return layout;
const auto& maze = generate->maze;
layout.local = {{{maze.entrance_x,maze.entrance_y},{maze.exit_x,maze.exit_y}}};
auto resolved = layout.local;
for (const auto& item : editor_.frame.scene().items) {
if (item.owner != id || !item.maze_solution || item.maze_solution->elements.empty()) continue;
const auto to_local = core::compose(*inverse,item.world_matrix);
resolved = {{core::transform_point(to_local,item.maze_solution->elements.front().points[0]),
   core::transform_point(to_local,item.maze_solution->elements.back().points[0])}};
break;
}
if (maze.automatic_openings) layout.local = resolved;
for (std::size_t i=0;i<2;++i) {
layout.world[i] = core::transform_point(*world,layout.local[i]);
layout.resolved[i] = core::transform_point(*world,resolved[i]);
}
layout.inverse = *inverse;
layout.visible = true;
return layout;
}

void ProductCanvas::configure_motion_path_timer() {
  recording_path_job_.set_ready_callback([this] {
    QMetaObject::invokeMethod(this,[this] {
      submit_scene();
      if (recording_path_ && !recording_path_->path->error.empty())
        status_changed_(QString::fromStdString(recording_path_->path->error));
    },Qt::QueuedConnection);
  });
  // A single queued wake consumes the latest published preview/refinement. Its
  // QObject context drops pending deliveries on destruction; the destructor
  // detaches the worker callback before tearing down any canvas state.
  const auto queued = std::make_shared<std::atomic_bool>(false);
  motion_path_job_.set_ready_callback([this, queued] {
    if (queued->exchange(true)) return;
    if (!QMetaObject::invokeMethod(this, [this, queued] {
          queued->store(false);
          // Capture current intent before polling, just as on an ordinary paint.
          // An old wake must not restore obsolete selection/range/audition state.
          submit_motion_path_completion();
        }, Qt::QueuedConnection)) queued->store(false);
  });
  // Retained solely for evidence polling (isolate_motion_path_completion_for_evidence).
  motion_path_timer_.setInterval(16);
  connect(&motion_path_timer_, &QTimer::timeout, this, [this] {
    if (!motion_path_job_.busy()) motion_path_timer_.stop();
  });
}

bool ProductCanvas::motion_path_hover(QPointF position) {
  const auto projection = current_projection();
  QStringList labels;
  for (const auto& path : motion_paths_) for (const auto& sample : path->samples) {
    if (!sample.valid || (!sample.timing_dot && sample.keys.empty())) continue;
    const auto view = projection.world_to_view(sample.world);
    if (std::hypot(view.x-position.x(),view.y-position.y()) > 8) continue;
    labels.push_back(QStringLiteral("%1 · Frame %2")
        .arg(QString::fromStdString(std::string(editor_.session.document().name_of(path->owner))))
        .arg(sample.frame,0,'g',12));
    for (const auto& ref : sample.keys) if (const auto* track = editor_.session.document().find_container_animation_track(ref.track))
      labels.push_back(QStringLiteral("%1: %2")
          .arg(QString::fromStdString(std::string(editor_.session.document().name_of(track->owner))))
          .arg(QString::fromStdString(track->property)));
  }
  if (labels.empty()) return false;
  labels.push_back(QStringLiteral("Click to select · drag position keys to offset X/Y"));
  setToolTip(labels.join(QStringLiteral("\n"))); setCursor(system_cursor(Qt::PointingHandCursor));
  motion_hover_active_ = true; return true;
}

void ProductCanvas::prepare_motion_paths() {
  // Start the existing bounded job before shell refresh, without an early present.
  renderer::CanvasOverlay pending;
  append_motion_paths(pending);
}

void ProductCanvas::append_motion_paths(renderer::CanvasOverlay& overlay) const {
  QElapsedTimer diagnostic_timer;
  if (motion_path_diagnostics_enabled_) diagnostic_timer.start();
  const auto& document = editor_.motion.animation_display_document();
  const auto& selection = editor_.session.selection().ordered;
  if (selection.size() > 128) {
    motion_path_job_.request({}); motion_path_timer_.stop(); motion_paths_.clear();
    return;
  }
  motion_paths_.clear();
  overlay.motion_path_frame = editor_.timeline.current_frame();
  overlay.active_motion_path = editor_.session.selection().primary;
  const auto frame = editor_.timeline.current_frame();
  const auto range = editor_.motion.motion_path_range();
  const auto fps = editor_.timeline.active_timeline().fps;
  const bool reuse = motion_path_capture_frame_ == frame && motion_path_capture_range_ == range &&
      motion_path_capture_pivots_.size() == selection.size() &&
      motion_path_job_.matches_source(document, selection, fps);
  application::MotionPathJob::Request request;
  if (!reuse) {
    const auto budget = std::max<std::size_t>(1, 1000 / std::max<std::size_t>(1,selection.size()));
    request.fps = fps;
    motion_path_capture_pivots_.clear();
    for (const auto& id : selection) {
      auto input = core::MotionPathCache::input(document,id);
      motion_path_capture_pivots_.push_back(core::MotionPathCache::pivot(input, frame));
      auto display_range = core::MotionPathCache::range_for(input, frame, range);
      if (motion_key_drag_ && motion_key_drag_->active) {
        const auto frozen = std::ranges::find(motion_key_drag_->ranges,id,&std::pair<core::Uuid,core::MotionPathRange>::first);
        if (frozen != motion_key_drag_->ranges.end()) display_range = frozen->second;
      }
      request.entries.push_back({std::move(input), display_range, std::min<std::size_t>(100,budget)});
    }
    motion_path_capture_frame_ = frame;
    motion_path_capture_range_ = range;
  }
  if (motion_path_diagnostics_enabled_) {
    if (!reuse) ++motion_path_request_metrics_.captures;
    motion_path_request_metrics_.capture_ms += diagnostic_timer.nsecsElapsed() / 1e6;
    diagnostic_timer.restart();
  }
  if (!reuse) motion_path_job_.request(std::move(request));
  (void)motion_path_job_.poll();
  if (motion_path_diagnostics_enabled_)
    motion_path_request_metrics_.request_poll_ms += diagnostic_timer.nsecsElapsed() / 1e6;
  if (motion_path_job_.busy()) {
    if (!motion_path_timer_.isActive()) motion_path_timer_.start();
  }
  for (std::size_t i = 0; i < motion_path_job_.paths().size(); ++i) {
    const auto& path = motion_path_job_.paths()[i];
    if (!path || path->stationary) continue;
    motion_paths_.push_back(path); overlay.motion_paths.push_back(path);
    if (motion_path_capture_pivots_[i]) overlay.motion_path_pivots.push_back(*motion_path_capture_pivots_[i]);
  }
}

bool ProductCanvas::semantic_navigation_press(Qt::MouseButton button, Qt::KeyboardModifiers modifiers) const {
  return hotkeys().gesture("CanvasPan", hotkey_mouse_trigger(button), modifiers, navigation_held_keys_);
}

void ProductCanvas::mousePressEvent(QMouseEvent* event) {
  vecto::core::interaction_trace("PRESS", "button=%d x=%.0f y=%.0f", int(event->button()),
      event->position().x(), event->position().y());
    if (event->button() != Qt::LeftButton && vecto::ui::TabletInput::parked_pointer(*event)) {
      // A Wayland pen side button presses at the parked mouse pointer; use the pen's position.
      const QPointF view = mapFromGlobal(QPointF(vecto::ui::TabletInput::cursor_position()));
      QMouseEvent at_pen(event->type(), view, mapToGlobal(view), event->button(), event->buttons(),
                         event->modifiers(), event->pointingDevice());
      mousePressEvent(&at_pen);
      event->setAccepted(at_pen.isAccepted());
      return;
    }
    const auto pen_press = std::exchange(pencil_tablet_press_, std::nullopt);
    pointer_view_ = event->position();
    setFocus(Qt::MouseFocusReason);
    if (freeform_gesture_ && freeform_gesture_->color) {
      // A Wayland pen side button can press at the parked mouse pointer; keep the pen's position.
      const QPointF view = vecto::ui::TabletInput::parked_pointer(*event)
          ? mapFromGlobal(QPointF(vecto::ui::TabletInput::cursor_position())) : event->position();
      // Other buttons are swallowed: tapping C, not a click, changes the channel.
      if (event->button() == Qt::LeftButton) {
        freeform_gesture_->sample_pressed = true; sync_color_key_sampling(view);
      }
      event->accept(); return;
    }
    if (spatial_viewport_press(event->position(),event->button(),event->modifiers())) { event->accept(); return; }
    // Navigation takes priority over every drawing tool, including Pencil hover.
    if (camera_navigation_mode_ != CameraNavigationMode::edit) {
      const auto trigger = hotkey_mouse_trigger(event->button());
      const bool pan = hotkeys().gesture("CameraPan", trigger, event->modifiers(), navigation_held_keys_);
      if (pan || hotkeys().gesture("CameraLook", trigger, event->modifiers(), navigation_held_keys_))
        (void)begin_spatial_navigation(event->position(),event->button(),pan);
      event->accept(); return;
    }
    if (rotate_gesture_.press(event)) return;
    if (hotkeys().gesture("CanvasPan", hotkey_mouse_trigger(event->button()), event->modifiers(), navigation_held_keys_)) {
      pan_button_ = event->button();
      begin_pan(event->position());
      event->accept();
      return;
    }
    if (event->button() == Qt::LeftButton && canvas_part_picking()) {
      (void)handle_character_pick(event->position());
      event->accept(); return;
    }
    if (zoom_gesture_.pointer(event)) return;
    if (rotate_gesture_.pointer(event)) return;
    if (event->button() == Qt::LeftButton && begin_focus_handle_drag(event->position())) { event->accept(); return; }
    if (selection_transform_.pointer(event)) return;
    if (tracking_press(event)) return;
    if (audio_handle_press(event)) return;
    if (cryptomatte_pick_press(event->position(), event->modifiers(), event->button())) { event->accept(); return; }
    // A tween in-between is not key cel A: drawing tools refuse there instead of editing A.
    if (event->button() == Qt::LeftButton && editor_.session.selection().primary &&
        (pen_tool_active_ || pencil_tool_active_ || blob_brush_tool_active_ || knife_tool_active_ || twirl_tool_active_ ||
         shape_builder_tool_active_ || primitive_tool_kind_ || text_tool_active_ || artistic_text_tool_active_ ||
         fill_tool_active_ || node_tool_active_ || corner_tool_active_ || stroke_width_tool_active_) &&
        editor_.drawing_layers.drawing_tween_inbetween(*editor_.session.selection().primary)) {
      status_changed_(QStringLiteral("This frame is a tween in-between: go to a key cel to draw"));
      event->accept(); return;
    }
    if (event->button() == Qt::LeftButton && begin_armed_bone_draw(event->position())) { event->accept(); return; }
    if (event->button() == Qt::LeftButton && dimension_pointer(event->position(), true, event->modifiers())) { event->accept(); return; }
    // Shift-and-trace claims the canvas drag before any tool while it is on.
    if (event->button() == Qt::LeftButton && shift_trace_press(event->position(), event->modifiers())) {
      event->accept(); return;
    }
    if (event->button() == Qt::LeftButton && begin_freeform_pointer(event->position(), event->modifiers())) {
      event->accept(); return;
    }
    if (fill_pointer(event->position(), 0, event->button())) { event->accept(); return; }
    if (pixel_selection_pointer(event->position(), event->modifiers(), 0, event->button())) { event->accept(); return; }
    if (event->button() == Qt::LeftButton && move_shortcut_held_) {
      if (const auto hit=spatial_focus_at(event->position())) spatial_focus_=hit;
      move_shortcut_used_ = true;
      if (editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
      // A shown Transform FX or Transform node box: held V moves its Position, from anywhere.
      if (transform_box_layout()) {
        handle_modifiers_ = event->modifiers();
        begin_handle_drag(TransformHandle::transform_box_move, event->position());
        if (active_handle_) grabMouse();
        event->accept(); return;
      }
      move_shortcut_drag_ = begin_selection_move(event->position(), event->modifiers(), true);
      event->accept(); return;
    }
    if (event->button() == Qt::LeftButton && primitive_tool_kind_) {
    begin_primitive_draw(event->position(), event->modifiers());
      event->accept(); return;
    }
    if (event->button() == Qt::LeftButton &&
        motion_path_press(event->position(), event->modifiers())) { event->accept(); return; }
    if (event->button() == Qt::LeftButton) {
      // Clicking the canvas accepts any live inspector/font preview before a
      // transform gesture tries to claim the editor transaction.
      if (editor_.session.transaction_active()) (void)editor_.session.commit_transaction();
      if (const auto hit=spatial_focus_at(event->position())) spatial_focus_=hit;
      if (node_tool_active_ || corner_tool_active_ || stroke_width_tool_active_)
        select_knife_cutter(event->position(), event->modifiers());
      if(begin_hinge_drag(event->position(),event->modifiers())){event->accept();return;}
      if(rig_chain_pick_){(void)handle_rig_chain_pick(event->position());event->accept();return;}
      if(begin_rig_drag(event->position(),event->modifiers())){event->accept();return;}
      const auto world = current_projection().view_to_world(
          {event->position().x(), event->position().y()});
      if (stroke_width_tool_active_) {
        (void)begin_stroke_width_drag(event->position(), event->modifiers());
        event->accept(); return;
      }
      if (blend_spine_pick_) {
        const auto target = object_reference_at_global(
            mapToGlobal(event->position().toPoint()));
        const auto kind = target ? editor_.session.document().node_kind(*target) : std::nullopt;
        const bool eligible = kind && (*kind == core::NodeKind::path ||
            (*kind >= core::NodeKind::circle && *kind <= core::NodeKind::grid));
        if (eligible) {
          const auto result = editor_.session.set_selection(*blend_spine_pick_).ok
              ? editor_.properties.set_properties(
                    {{std::string(core::kBlendSpine), target->text()}},
                    "Set Blend Spine")
              : core::ActionResult{false, "Blend selection failed"};
          status_changed_(QString::fromStdString(
              result.ok ? "Blend spine selected" : result.message));
          if (result.ok) blend_spine_pick_.reset();
          submit_scene(); changed_();
        } else {
          status_changed_(QStringLiteral("Blend spine · click a path or parametric shape"));
        }
        event->accept(); return;
      }
      if (blend_tool_active_) {
        (void)handle_blend_press(event->position());
        event->accept(); return;
      }
      if (point_cloud_tool_active_) {
        if (begin_point_cloud_stroke(event->position(), event->modifiers())) grabMouse();
        event->accept(); return;
      }
      if (paint_field_tool_active_) {
        // The pen's eraser end erases with its own size; a mouse uses the tip settings.
        if (const auto* device = event->pointingDevice())
          set_paint_field_eraser_end(device->pointerType() == QPointingDevice::PointerType::Eraser);
        if (begin_paint_line_resize(event->position(), event->modifiers()) ||
            begin_paint_field_stroke(event->position(), event->modifiers()))
          grabMouse();
        event->accept(); return;
      }
      if (shape_builder_tool_active_) {
        if (event->modifiers().testFlag(Qt::ShiftModifier)) {
          add_shape_builder_source(world);
        } else if (!begin_shape_builder_gesture(
                       world, event->modifiers().testFlag(Qt::AltModifier))) {
          confirm_shape_builder_session();
        }
        event->accept(); return;
      }
      if (pencil_tool_active_) {
        if (const auto component = knife_tool_active_ || blob_brush_tool_active_ || twirl_tool_active_ ? std::nullopt : hit_path_component(event->position());
            component && begin_path_component_drag(event->position(), event->modifiers())) {
          event->accept(); return;
        }
        if (twirl_pointer(event->position(), event->modifiers(), 0)) { event->accept(); return; }
        if (blob_brush_resize_pointer(event->position(), event->modifiers(), 0)) { event->accept(); return; }
        if (pen_press) {
          // Pen samples and release continue in tabletEvent with live pressure.
          pencil_tablet_gesture_ = begin_pencil_stroke(event->position(), pen_press->first, pen_press->second);
          if (pencil_tablet_gesture_) grabMouse();
        } else if (begin_pencil_stroke(event->position(), 1.0, false)) grabMouse();
        event->accept(); return;
      }
      if (pen_tool_active_ && handle_pen_press(event->position(), event->modifiers())) {
        event->accept(); return;
      }
      if (handle_artistic_text_press(event->position())) {
        event->accept(); return;
      }
      if (text_tool_active_ && !editor_.session.text_edit() && begin_text_edit_at(event->position())) {
        event->accept(); return;
      }
      if (text_tool_active_ && !editor_.session.text_edit()) {
        text_frame_active_ = true;
        text_frame_start_ = text_frame_end_ = event->position();
        submit_scene(); grabMouse();
        event->accept(); return;
      }
      if (editor_.session.text_edit()) {
        (void)editor_.text.commit_text_edit();
        text_editor_->hide();
        submit_scene();
      }
      if (gradient_sampling_) {
        begin_gradient_sample_stroke(event->position());
        event->accept(); return;
      }
      if (corner_tool_active_ && begin_corner_radius_drag(event->position())) {
        event->accept(); return;
      }
      if (node_tool_active_ && refuse_primitive_node_edit(event->position())) {
        event->accept(); return;
      }
      if (node_tool_active_ && (begin_path_component_drag(event->position(), event->modifiers()) ||
                                begin_path_segment_drag(event->position()))) {
        event->accept(); return;
      }
      if (begin_material_gradient_drag(event->position()) ||
          begin_path_gradient_stop_drag(event->position())) {
        event->accept(); return;
      }
      if (gradient_tool_active_ && begin_gradient_tool_draw(event->position())) {
        event->accept(); return;
      }
      const auto handle = hit_transform_handle(event->position());
      // A Lens Flare ghost marker selects its element in the inspector; a population
      // light's disc makes that light the one the canvas guide shows.
      if (!handle && event->modifiers() == Qt::NoModifier &&
          (select_lens_flare_marker(event->position()) || select_lens_flare_light(event->position()))) {
        event->accept(); return;
      }
      // Inside a Transform box is not a handle to key: Alt keeps its canvas meaning there.
      if (handle && *handle != TransformHandle::transform_box_move && event->modifiers() == Qt::AltModifier &&
          key_parameter_handle(*handle)) {
        event->accept(); return;
      }
      const bool origin_move = handle == TransformHandle::pivot && origin_circle();
      if (handle && !origin_move) {
        handle_modifiers_ = event->modifiers();
        hovered_handle_ = handle;
        begin_handle_drag(*handle, event->position());
        if (active_handle_) grabMouse();
        event->accept();
        return;
      }
      std::optional<core::Uuid> hit = origin_move ? editor_.session.selection().primary
          : active_nested_edit_target_at(event->position());
      std::optional<core::Uuid> artboard_hit;
      auto candidates = origin_move ? std::vector<core::Uuid>{}
          : canvas_pick_candidates(event->position());
      // A directly selected source keeps its frame; ordinary overlapping owners
      // still cycle on repeated clicks instead of getting trapped by that frame.
      if (hit && (std::ranges::find(candidates, *hit) == candidates.end() ||
          candidates != last_candidates_ ||
          (event->position() - last_click_).manhattanLength() > 3.0)) candidates.clear();
      if (!candidates.empty()) {
        const bool repeated = (event->position() - last_click_).manhattanLength() <= 3.0 &&
            candidates == last_candidates_;
        overlap_index_ = repeated ? (overlap_index_ + 1) % candidates.size() : 0;
        hit = candidates[overlap_index_];
        last_candidates_ = candidates;
        last_click_ = event->position();
      }
      if (!hit) {
        for (auto board = editor_.frame.scene().artboards.rbegin();
             board != editor_.frame.scene().artboards.rend(); ++board) {
          const auto local = core::inverse_transformed_point(world, board->transform);
          if (local && local->x >= 0.0 && local->x <= board->width &&
              local->y >= 0.0 && local->y <= board->height) {
            artboard_hit = board->id;
            break;
          }
        }
      }
      if (!origin_move && !node_tool_active_ && !corner_tool_active_ && !gradient_tool_active_ &&
          begin_artboard_grid_drag(event, world, hit))
        return;
      const auto selection_before = editor_.session.selection().ordered;
      const bool path_focus = (node_tool_active_ || corner_tool_active_) &&
          editor_.session.selection().primary &&
          (editor_.session.document().find_path(*editor_.session.selection().primary) ||
           (corner_tool_active_ && primitive_corner_preview_ &&
            primitive_corner_preview_->path.id == *editor_.session.selection().primary));
      if (path_focus) {
        path_marquee_press_ = PathMarqueePress{
            hit, artboard_hit, event->modifiers()};
        marquee_start_ = marquee_end_ = event->position();
        grabMouse(); event->accept(); return;
      }
      if (!hit && artboard_hit && editor_.artboards.activate_artboard(*artboard_hit).ok)
        submit_scene();
      if (hit) {
        const bool selected_hit = std::ranges::find(editor_.session.selection().ordered, *hit) !=
            editor_.session.selection().ordered.end();
        const bool copy_drag = event->modifiers().testFlag(Qt::AltModifier);
        // Alt reserves Ctrl for linked-copy and Shift for the movement
        // constraint. Neither chord component may mutate canvas selection.
        const auto gesture = copy_drag
            ? (selected_hit ? core::SelectionGesture::add
                            : core::SelectionGesture::replace)
            : event->modifiers().testFlag(Qt::ShiftModifier)
                ? core::SelectionGesture::add
                : event->modifiers().testFlag(Qt::ControlModifier)
                    ? core::SelectionGesture::toggle
                    : selected_hit && editor_.session.selection().ordered.size() > 1
                        ? core::SelectionGesture::add
                        : core::SelectionGesture::replace;
        if (!origin_move) (void)editor_.session.select(*hit, gesture);
        // A plain click on a shape styled by a Set Appearance node also selects that node.
        if (!origin_move && gesture == core::SelectionGesture::replace)
          select_graph_appearance_node_at(event->position(), *hit);
        const auto* owner = editor_.session.document().owning_artboard(*hit);
        if (owner && owner->id != editor_.session.active_artboard_id() &&
            editor_.artboards.activate_artboard(owner->id).ok) submit_scene();
      } else {
        marquee_modifiers_ = event->modifiers();
        marquee_selection_ = selection_before;
        if (!event->modifiers().testFlag(Qt::ShiftModifier) &&
            !event->modifiers().testFlag(Qt::ControlModifier)) {
          (void)editor_.session.clear_selection();
          if (artboard_hit) artboard_selected_();
        }
        marquee_active_ = true;
        marquee_start_ = marquee_end_ = event->position();
        submit_scene();
      }
      update_overlays();
      if (editor_.session.selection().ordered != selection_before) changed_();
      if (hit && !node_tool_active_ && !corner_tool_active_ &&
          !gradient_tool_active_ &&
          !editor_.session.document().effective_lock(*hit, core::LockScope::transform)) {
        (void)begin_selection_move(event->position(), event->modifiers(), origin_move);
      }
    } else if (event->button() == Qt::RightButton) {
      if (blend_tool_active_ || blend_spine_pick_) cancel_blend_tool();
      else if (shape_builder_tool_active_) confirm_shape_builder_session();
      else show_context_menu(event->position(), event->globalPosition().toPoint());
    }
  }

void ProductCanvas::begin_pan(QPointF view) {
  // Switching from Qt's implicit capture can send UngrabMouse. Acquire first so
  // that transition cannot clear the new navigation gesture.
  if (mouseGrabber() != this) grabMouse();
  pan_start_ = view;
  navigation_latest_ = view;
  navigation_stylus_motion_ = false;
  pointer_view_ = view;
  panning_ = true;
  pan_updates_.begin_gesture();
}

void ProductCanvas::update_pan(QPointF view) {
  if (!panning_) return;
  pointer_view_ = view;
  fit_canvas_view_ = false;
  // Pan is in unrotated view pixels; turn the screen drag back into that space.
  const auto delta = view - pan_start_;
  const auto unrotated = core::make_view_orientation(view_rotation_, {})
      .vector_from_screen({delta.x(), delta.y()});
  camera_pan_ += QPointF(unrotated.x, unrotated.y);
  pan_start_ = view;
  camera_.pan = {camera_pan_.x(), camera_pan_.y()};
  presenter_.note_navigation();
  submit_scene_and_overlays();
  hold_playback_cache_for_navigation();
}

void ProductCanvas::end_pan(bool keep_capture, QPointF final_view) {
  if (panning_) pan_updates_.flush(final_view);
  panning_ = false;
  if (!keep_capture && mouseGrabber() == this) releaseMouse();
}

void ProductCanvas::apply_navigation(core::CanvasCamera camera, bool fitted) {
  camera_ = camera;
  fit_canvas_view_ = fitted;
  camera_pan_ = {camera.pan.x, camera.pan.y};
  presenter_.note_navigation();
  submit_scene_and_overlays();
  hold_playback_cache_for_navigation();
}

void ProductCanvas::hold_playback_cache_for_navigation() {
  // Zooming and panning come in runs: wheel steps, and drags a fraction of a second apart.
  // With the usual settle, each pause started a cache fill of a view the next step left,
  // and its renders and readbacks stalled that step. Wait until the view has rested.
  constexpr std::chrono::milliseconds settle{1000};
  playback_cache_settle_.setRemainingTime(settle.count());
  core::PlaybackCache::instance().note_interaction(settle);
}

void ProductCanvas::fit_canvas() {
  const auto orientation = core::make_view_orientation(view_rotation_, {});
  if (orientation.sin == 0.0) {
    apply_navigation({}, true);
    return;
  }
  // A turned view fits the artboard's turned bounds, centered as usual.
  const auto board = editor_.frame.scene().artboard_bounds;
  const double cos = std::abs(orientation.cos);
  const double sin = std::abs(orientation.sin);
  const double turned_width = board.width * cos + board.height * sin;
  const double turned_height = board.width * sin + board.height * cos;
  apply_navigation(canvas_camera_framing(board, width(), height(),
      {board.x + (board.width - turned_width) * 0.5, board.y + (board.height - turned_height) * 0.5,
       turned_width, turned_height}));
}

void ProductCanvas::set_zoom_scale(double scale) {
  if (!std::isfinite(scale) || scale <= 0.0) return;
  const auto center = current_projection().view_to_world({width() * 0.5, height() * 0.5});
  apply_navigation(canvas_camera_at(editor_.frame.scene().artboard_bounds,
      width(), height(), center, scale / devicePixelRatioF()));
}

void ProductCanvas::frame_selected(double maximum_scale) {
  if (frame_spatial_selection(editor_.session.selection().ordered,maximum_scale)) return;
  std::optional<core::Rect> bounds;
  const auto include = [&bounds](core::Rect world) {
    bounds = bounds ? core::united(*bounds, world) : world;
  };
  std::unordered_set<std::string> selected, found;
  for (const auto& id : editor_.session.selection().ordered) selected.insert(id.text());
  // One pass for large multi-selections; proxies also retain nested source bounds.
  for (const auto& proxy : editor_.frame.scene().manipulation_proxies) {
    if (!selected.contains(proxy.owner.text())) continue;
    include(core::transformed_bounds(proxy.local_bounds, proxy.world_matrix));
    found.insert(proxy.owner.text());
  }
  for (const auto& id : editor_.session.selection().ordered) {
    if (found.contains(id.text())) continue;
    if (const auto geometry = find_selected_geometry(id)) {
      include(core::transformed_bounds(geometry->local_bounds, geometry->world_matrix));
    }
  }
  if (bounds) apply_navigation(canvas_camera_framing(
      editor_.frame.scene().artboard_bounds, width(), height(), *bounds,
      maximum_scale>0 ? maximum_scale/devicePixelRatioF() : 0));
}

void ProductCanvas::frame_item(const core::Uuid& id) {
  if (frame_spatial_selection(std::span{&id,1})) return;
  if (const auto* board = editor_.session.document().find_artboard(id)) {
    apply_navigation(canvas_camera_framing(editor_.frame.scene().artboard_bounds,
        width(), height(), core::transformed_bounds({0, 0, board->width, board->height},
            core::affine_from(board->transform))));
  } else if (const auto geometry = find_selected_geometry(id)) {
    apply_navigation(canvas_camera_framing(editor_.frame.scene().artboard_bounds,
        width(), height(), core::transformed_bounds(geometry->local_bounds, geometry->world_matrix)));
  }
}

}  // namespace vecto::ui::windows
