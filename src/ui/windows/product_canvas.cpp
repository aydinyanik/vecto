#include "product_canvas.hpp"
#include "refinement_input_probe.hpp"
#include "vecto/core/interaction_trace.hpp"
#include "attribute_help.hpp"
#include "character_edit_state.hpp"
#include "../tablet_input.hpp"
#include "timeline_playback_cache.hpp"
#include "product_canvas_path_tracer.hpp"
#include "vecto/core/appearance_commands.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/image_commands.hpp"
#include "vecto/core/path_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/text_commands.hpp"
#include "vecto/core/tool_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "../system_cursor.hpp"
#include "hotkey_preferences.hpp"
#include "canvas_pixel_preview.hpp"
#include "canvas_separation_preview.hpp"

#include <memory>

namespace vecto::ui::windows {

ProductCanvas::ProductCanvas(core::EditorServices& editor, std::function<void()> changed,
               std::function<void(QString)> failed,
               std::function<void(QString)> status_changed,
               std::function<void()> artboard_selected, QWidget* parent)
  : QWidget(parent),
      editor_(editor), changed_(std::move(changed)), failed_(std::move(failed)),
      status_changed_(std::move(status_changed)),
      artboard_selected_(std::move(artboard_selected)),
      gesture_updates_(this, [this](QPointF point) { apply_gesture_sample(point); }),
      point_cloud_updates_(this, [this](QPointF point) { update_point_cloud_stroke(point); }),
      pencil_preview_updates_(this, [this](QPointF) {
        if (pencil_gesture_active_) submit_scene();
      }, false) {
  if (qEnvironmentVariableIsSet("VECTO_GLTF_DESKTOP_TIMING")) presenter_.enable_presentation_feedback();
  // A Final refinement that input interrupted is asked for again once input rests.
  install_refinement_input_probe();
  presenter_.set_refinement_abandoned_callback([guard = QPointer<ProductCanvas>(this)] {
    if (!guard) return;
    QMetaObject::invokeMethod(guard, [guard] {
      if (guard) guard->retry_final_refinement();
    }, Qt::QueuedConnection);
  });
  setObjectName(QStringLiteral("skiaCanvas"));
  // The Character section's chains, active chain and Pick mode show on the canvas, and so do the Retarget
  // window's map and armed row.
  // Listeners are called through copies, so the last armed row lives outside the lambda.
  listen_character_edit(this, [this, armed = std::make_shared<core::Uuid>()] {
    const bool arming = *armed != retarget_canvas_state().armed;
    *armed = retarget_canvas_state().armed;
    if (!armed->empty()) {
      setCursor(system_cursor(Qt::CrossCursor));
      if (arming) status_changed_(retarget_pick_status(editor_.session.document()));
    } else if (character_edit_state().picking) {
      setFocus(Qt::OtherFocusReason);
      setCursor(system_cursor(Qt::CrossCursor));
      status_changed_(QStringLiteral("Pick · click parts of the character to add them to the chain or take them "
                                     "out · Escape ends picking"));
    } else {
      unsetCursor();
    }
    update_overlays();
  });
  const auto background = QSettings().value(QStringLiteral("view/transparencyBackground")).toString();
  if (const auto value = core::parse_transparency_background(background.toStdString()))
    editor_.session.set_default_transparency_background(*value);
  editor_.images.set_appearance_probe_renderer(renderer::make_appearance_renderer([guard=QPointer<ProductCanvas>(this)](const core::Uuid& image) {
    if (guard) QMetaObject::invokeMethod(guard,[guard,image] {
      if (!guard) return;
      guard->editor_.images.video_frame_ready(image); guard->changed_(); guard->submit_scene();
    },Qt::QueuedConnection);
  }));
  setAccessibleName(QStringLiteral("Vecto artboard canvas"));
  setAccessibleDescription(QStringLiteral(
      "Application-owned Skia Ganesh canvas with editable objects, curves, nodes, and handles"));
  setFocusPolicy(Qt::StrongFocus);
  // Right-click menus are opened from the canvas's own mouse handlers. Qt's
  // follow-up QContextMenuEvent must not reach the attribute-help broker,
  // which would pop a second, Help-only menu after the canvas menu closes.
  setContextMenuPolicy(Qt::PreventContextMenu);
  setMouseTracking(true);
  configure_point_cloud_flow_timer();
  setAcceptDrops(true);
  native_geometry_ = NativeCanvasGeometry::install(*this, presenter_);
  setAttribute(Qt::WA_NativeWindow, true);
  setAttribute(Qt::WA_PaintOnScreen, true);
  setAttribute(Qt::WA_NoSystemBackground, true);
  setAttribute(Qt::WA_OpaquePaintEvent, true);
  setAutoFillBackground(false);
  selection_overlay_ = std::make_unique<NativeSelectionOverlay>();
  resize_commit_timer_.setSingleShot(true);
  resize_commit_timer_.setTimerType(Qt::PreciseTimer);
  // Coalesce native exposes and resize notifications in the same GUI turn.
  // A fixed delay adds a frame of latency, while painting inline can redraw
  // the obsolete extent before the resize is committed.
  resize_commit_timer_.setInterval(0);
  connect(&resize_commit_timer_, &QTimer::timeout, this, [this] {
    if (!isVisible() || !presenter_.healthy()) return;
    submit_scene();
  });
  display_output_timer_.setInterval(1000);
  connect(&display_output_timer_, &QTimer::timeout, this, [this] {
    sync_hdr_peak_override();  // Follows the window onto another monitor.
    if (presenter_.poll_display_output() && !presenter_.healthy()) report_failure();
  });
  resize_settle_timer_.setSingleShot(true);
  resize_settle_timer_.setInterval(120);
  connect(&resize_settle_timer_, &QTimer::timeout, this, [this] {
    if (!isVisible() || !presenter_.healthy() || physical_extent().empty()) return;
    pending_resize_extent_ = {};
    if (!presenter_.commit_resize(physical_extent())) { report_failure(); return; }
    submit_scene();
  });
  configure_command_search_preview_timer();
  QWidget* toolbar_parent = this;
#ifdef __linux__
  // These controls are installed in the raster quick toolbar. Constructing
  // them under WA_PaintOnScreen makes them native and promotes the entire
  // toolbar/dock ancestry when the layout subsequently reparents them.
  toolbar_parent = parent ? parent : this;
#endif
  mode_switch_ = new CanvasModeSwitch(editor_, [this] {
    if (camera_navigation_mode_ != CameraNavigationMode::edit) set_camera_navigation_mode(CameraNavigationMode::edit);
    else update_overlays();
    changed_();
  }, toolbar_parent);
  mode_switch_->move(12, 12);
  mode_switch_->hide();
  keep_children_toggle_ = new QCheckBox(QStringLiteral("Keep Children in Place"), toolbar_parent);
  keep_children_toggle_->setObjectName(QStringLiteral("KeepChildrenInPlace"));
  bind_attribute_help(keep_children_toggle_, QStringLiteral("KeepChildrenInPlace"), {},
                      QStringLiteral("Keep Children in Place"));
  keep_children_toggle_->setChecked(editor_.tools.keep_children_in_place());
  keep_children_toggle_->setFocusPolicy(Qt::NoFocus);
  connect(keep_children_toggle_, &QCheckBox::toggled, this,
          [this](bool keep) { editor_.tools.set_keep_children_in_place(keep); });
  keep_children_toggle_->hide();
  channel_picker_ = new CanvasChannelPicker(editor_, [this] { update_overlays(); changed_(); }, toolbar_parent);
  channel_picker_->move(12, 12);
  initialize_camera_navigation();
  initialize_perspective_plane_control();
  configure_motion_path_timer();
  configure_field_heat_map_timer();
  pixel_art_preview_ = std::make_unique<CanvasPixelPreview>(editor_, [this] { submit_scene(); });
  separation_preview_ = std::make_unique<CanvasSeparationPreview>(editor_, [this] { submit_scene(); }, [this] {
    const auto projection = current_projection();
    return projection.scale * projection.device_scale;
  });
  initialize_playback_cache_preferences();
  configure_playback_cache_idle_timer();
  auto_key_border_ = new CanvasAutoKeyBorder(this);
  scale_notice_ = new CanvasScaleNotice(this, [this] {
    if (editor_.session.transaction_active()) return;
    editor_.tools.set_canvas_resize_mode(core::CanvasResizeMode::shape);
    editor_.tools.set_canvas_widget_mode(core::CanvasWidgetMode::transform_box);
    update_overlays(); changed_();
  }, [this] {
    const auto result = editor_.timeline.set_auto_key(false);
    if (!result.ok) { failed_(QString::fromStdString(result.message)); return; }
    update_overlays(); changed_();
  }, [this] {
    submit_scene_and_overlays(); changed_();
  });
  scale_notice_->set_memory_actions([this] {
    set_playback_cache_mode(core::PlaybackCacheMode::full_frames); changed_();
  }, [this] {
    const auto result = trim_preview_range_to_cache(editor_);
    if (!result.ok) failed_(QString::fromStdString(result.message));
    submit_scene(); changed_();
  });
  corner_shared_limit_ = new QCheckBox(QStringLiteral("Shared limit"), this);
  corner_shared_limit_->setObjectName(QStringLiteral("CornerSharedLimit"));
  corner_shared_limit_->setAccessibleName(QStringLiteral("Shared corner limit"));
  corner_shared_limit_->setToolTip(QStringLiteral(
      "Limit all selected corners when the first selected corner reaches its maximum"));
  corner_shared_limit_->setChecked(true);
  corner_shared_limit_->hide();
  connect(corner_shared_limit_, &QCheckBox::toggled, this, [this](bool checked) {
    corner_shared_limit_enabled_ = checked;
    update_overlays();
    submit_scene();
    changed_();
  });
  // A translucent child cannot be composed correctly through the paintless DComp
  // host. Use a small transient layered tool window while editing instead.
  text_editor_ = new CanvasTextEditor;
  text_editor_->extend_context_menu = [this](QMenu& menu) {
    append_character_selection_context_menu(menu, editor_,
        [this] { submit_scene_and_overlays(); changed_(); }, failed_);
  };
  text_editor_->installEventFilter(this);
  text_editor_->hide();
  configure_artistic_text_editor_handles();
  connect(text_editor_, &QPlainTextEdit::textChanged, this, [this] {
    if (syncing_text_ || !editor_.session.text_edit()) return;
    const auto result = apply_widget_text_change();
    if (result.ok) {
      notify_value_preview();
    } else failed_(QString::fromStdString(result.message));
  });
  connect(text_editor_, &QPlainTextEdit::selectionChanged, this, [this] {
    if (syncing_text_ || !editor_.session.text_edit()) return;
    const QString content = text_editor_->toPlainText();
    const QTextCursor cursor = text_editor_->textCursor();
    const auto anchor = utf16_to_utf8_offset(content, cursor.anchor());
    const auto caret = utf16_to_utf8_offset(content, cursor.position());
    if (anchor && caret && editor_.text.set_text_selection(*anchor, *caret).ok) {
      text_editor_->viewport()->update();
    }
  });
  for (std::size_t index = 0; index < parameter_widgets_.size(); ++index) {
    auto* spin = new vecto::ui::ScrubbableDoubleSpinBox(this);
    spin->setObjectName(QStringLiteral("canvasParameter%1").arg(static_cast<int>(index)));
    spin->setRange(-100000.0, 1000000.0);
    spin->setDecimals(2);
    spin->setPrefix(index == 0 ? QStringLiteral("W ") :
                    index == 1 ? QStringLiteral("H ") :
                    index == 2 ? QStringLiteral("R ") : QStringLiteral("E "));
    spin->setDefaultValue(index == 0 ? 320.0 : index == 1 ? 240.0 : 0.0);
    spin->setEditingCanceledCallback([this] {
      if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
      if (primitive_corner_preview_backup_)
        primitive_corner_preview_ = std::move(primitive_corner_preview_backup_);
      submit_scene();
      update_overlays();
      changed_();
    });
    spin->installEventFilter(this);
    connect(spin, &QDoubleSpinBox::editingFinished, this,
            [this] { finish_parameter_transaction(); });
    connect(spin, &QDoubleSpinBox::valueChanged, this, [this, index](double value) {
      if (updating_overlays_ || !editor_.session.selection().primary) return;
      if (corner_tool_active_ && index == 0) {
        if (primitive_corner_preview_ && value <= 1.0e-12) return;
        if (!editor_.session.transaction_active() &&
            !editor_.session.begin_transaction("Set Live Path Corners").ok) return;
        if (primitive_corner_preview_ && !convert_corner_preview_to_path()) {
          (void)editor_.session.cancel_transaction(); update_overlays(); return;
        }
        const auto result = editor_.paths.stream_live_corner_radius(
            value, corner_shared_limit_enabled_);
        if (result.ok) notify_value_preview();
        else { failed_(QString::fromStdString(result.message)); update_overlays(); }
        return;
      }
      static constexpr std::array<std::string_view, 3> bend_ids{
          core::kBendStrength, core::kBendStart, core::kBendEnd};
      const auto* deformer = editor_.session.document().find_bend(*editor_.session.selection().primary);
      const bool bend = deformer && deformer->kind == core::DeformerKind::bend;
      const auto* primitive = editor_.session.document().find_primitive(*editor_.session.selection().primary);
      std::optional<std::string_view> property;
      if (primitive) {
        property = primitive_parameter_property(primitive->kind, index);
      } else if (bend && index < bend_ids.size()) {
        property = bend_ids[index];

      }
      if (!property) return;
      if (!editor_.session.transaction_active() &&
          !editor_.session.begin_transaction("Parameter Widget").ok) return;
      const auto result = editor_.properties.stream_properties(
          {core::PropertyEdit{std::string(*property), value}});
      if (result.ok) {
        notify_value_preview();
      } else { failed_(QString::fromStdString(result.message)); update_overlays(); }
    });
    parameter_widgets_[index] = spin;
  }
  bend_axis_widget_ = new QComboBox(this);
  bend_axis_widget_->setObjectName(QStringLiteral("canvasBendAxis"));
  bend_axis_widget_->addItem(QStringLiteral("Horizontal"), QStringLiteral("horizontal"));
  bend_axis_widget_->addItem(QStringLiteral("Vertical"), QStringLiteral("vertical"));
  bend_axis_widget_->setAccessibleName(QStringLiteral("bend.axis canvas parameter"));
  bind_combo_default(bend_axis_widget_, 0);
  connect(bend_axis_widget_, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (updating_overlays_ || index < 0) return;
    const auto result = editor_.properties.set_properties({{std::string(core::kBendAxis),
        bend_axis_widget_->itemData(index).toString().toStdString()}}, "Set Bend Axis");
    if (!result.ok) failed_(QString::fromStdString(result.message));
    else { submit_scene_and_overlays(); changed_(); }
  });
  (void)presenter_.submit(editor_.frame.scene());
  update_overlays();
  // Continuous input posts evaluations; each published frame is adopted and drawn on this thread.
  // The callback runs on the evaluation thread and only queues the adoption, once at a time.
  editor_.evaluation.set_asynchronous_evaluation(true, [this] {
    if (frame_adoption_queued_.exchange(true)) return;
    QMetaObject::invokeMethod(this, [this] { adopt_published_frame(); }, Qt::QueuedConnection);
  });
}

void ProductCanvas::adopt_published_frame() {
  frame_adoption_queued_ = false;
  (void)editor_.evaluation.adopt_published_frame();
  if (editor_.evaluation.frame_generation() != submitted_frame_generation_) submit_scene_and_overlays(false);
}

ProductCanvas::~ProductCanvas() {
  // Waits for the evaluation thread: no callback reaches this canvas afterwards.
  editor_.evaluation.set_asynchronous_evaluation(false, {});
  retire_freeform_editing(false);
  freeform_picker_keys_.reset();
  cancel_motion_keys(false);
  motion_path_job_.set_ready_callback({});
  recording_path_job_.set_ready_callback({});
  gradient_sample_readback_.cancel();
  unregister_canvas_color_source(this);
  if (text_overlay_host_) text_overlay_host_->removeEventFilter(this);
  delete text_editor_;
  text_editor_ = nullptr;
  path_tracer_.reset();  // Joins the tracer's worker and drains its layer first.
  playback_layer_fill_.reset();  // Its bodies live in the canvas GPU context.
  (void)presenter_.shutdown();
}

QPaintEngine* ProductCanvas::paintEngine() const { return nullptr; }

bool ProductCanvas::shape_builder_tool_active() const noexcept {
return shape_builder_tool_active_;
}

core::ShapeBuilderMode ProductCanvas::shape_builder_mode() const noexcept {
return shape_builder_mode_;
}

const core::SnapPreferences& ProductCanvas::snap_preferences() const noexcept {
return snap_preferences_;
}

void ProductCanvas::set_snap_preferences(core::SnapPreferences preferences) {
  snap_preferences_ = core::normalized_snap_preferences(preferences);
  active_snap_.reset();
  submit_scene();
}

std::size_t ProductCanvas::shape_builder_source_count() const noexcept {
return shape_builder_plan_ ? shape_builder_plan_->source_ids.size() : 0;
}

std::size_t ProductCanvas::shape_builder_region_count() const noexcept {
return shape_builder_selected_.size();
}

const QString& ProductCanvas::shape_builder_status() const noexcept {
return shape_builder_status_;
}

bool ProductCanvas::has_material_parameter_mesh() const noexcept {
for (const auto& item : editor_.frame.scene().items) {
if (std::ranges::any_of(item.appearance_program, [](const auto& entry) {
return static_cast<bool>(entry.material_mesh);
}) ||
std::ranges::any_of(item.appearance_layers, [](const auto& layer) {
return static_cast<bool>(layer.material_mesh);
}))
return true;
for (const auto& style : item.style_program)
if (std::ranges::any_of(style.entries, [](const auto& entry) {
return static_cast<bool>(entry.material_mesh);
}))
return true;
}
return false;
}

void ProductCanvas::enable_diagnostic_capture(bool enabled) noexcept {
  presenter_.enable_diagnostic_capture(enabled);
}

bool ProductCanvas::renderer_healthy() const noexcept { return presenter_.healthy(); }

void ProductCanvas::begin_motion_path_trace() { motion_path_job_.begin_trace(); }

void ProductCanvas::submit_motion_path_completion(bool before_widget_paint) {
  if (before_widget_paint && !motion_path_paint_completions_) return;
  if (!motion_path_job_.busy() || !motion_path_job_.ready()) return;
  if (!motion_path_completion_observer) { submit_scene(); return; }
  QJsonObject sections;
  const auto begin = application::MotionPathJobTrace::now_ns();
  const auto sequence = presenter_.metrics().frames_presented;
  submit_scene(&sections);
  const auto end = application::MotionPathJobTrace::now_ns();
  // A failed submit must not be associated with an earlier successful frame.
  motion_path_completion_observer(presenter_.metrics().frames_presented > sequence
      ? presenter_.metrics().frames_presented : 0, begin, end, sections, before_widget_paint);
}

void ProductCanvas::isolate_motion_path_completion_for_evidence(bool polling) {
  motion_path_paint_completions_ = false;
  if (!polling) return;
  motion_path_job_.set_ready_callback({});
  connect(&motion_path_timer_, &QTimer::timeout, this, [this] {
    submit_motion_path_completion();
  });
}

void ProductCanvas::enable_motion_path_diagnostics() noexcept { motion_path_diagnostics_enabled_ = true; }

auto ProductCanvas::motion_path_request_metrics() const noexcept -> MotionPathRequestMetrics {
return motion_path_request_metrics_;
}

PointerFrameMetrics ProductCanvas::pointer_frame_metrics() const noexcept {
return gesture_updates_.metrics();
}

NativeSelectionOverlay& ProductCanvas::selection_overlay() noexcept {
return *selection_overlay_;
}

QWidget* ProductCanvas::canvas_mode_control() const noexcept { return mode_switch_; }
QWidget* ProductCanvas::keep_children_control() const noexcept { return keep_children_toggle_; }
void ProductCanvas::sync_keep_children_control() {
  if (keep_children_toggle_) keep_children_toggle_->setChecked(editor_.tools.keep_children_in_place());
}
CanvasChannelPicker* ProductCanvas::canvas_channel_control() const noexcept { return channel_picker_; }

QWidget* ProductCanvas::perspective_plane_control() const noexcept { return perspective_plane_control_; }

std::optional<QRect> ProductCanvas::transform_handle_geometry(std::size_t index) const {
if (index >= 10 || !selection_overlay_->overlay_visible() ||
editor_.session.selection().ordered.empty() || (selection_transform_.multiple() && index == 9) ||
(editor_.tools.widget_mode() != core::CanvasWidgetMode::transform_box && !selection_transform_.multiple())) return std::nullopt;
if (origin_circle() && !circle_handle_visible(index)) return std::nullopt;
const auto points = transform_handle_points();
const int size = index >= 8 ? 11 : 9;
return QRect(qRound(points[index].x()) - size / 2,
 qRound(points[index].y()) - size / 2, size, size);
}

CanvasTextEditor& ProductCanvas::text_editor_widget() noexcept { return *text_editor_; }
void ProductCanvas::mouseMoveEvent(QMouseEvent* event) {
  clone_stamp_alt_ = event->modifiers().testFlag(Qt::AltModifier);  // Alt can change while another window has focus
  if (separation_preview_->enabled()) separation_preview_->set_cursor(world_point_for_view(event->position()));
  if (zoom_gesture_.pointer(event)) return;
  if (rotate_gesture_.pointer(event)) return;
  if (selection_transform_.pointer(event)) return;
  if (shift_trace_move(event->position()) || audio_handle_move(event->position()) ||
      artboard_grid_drag_move(event->position())) {
    event->accept();
    return;
  }
  if (freeform_gesture_) {
    // The mouse pointer the pen left parked must not steer a pen-driven color gesture.
    if (vecto::ui::TabletInput::parked_pointer(*event)) { event->accept(); return; }
    pointer_view_ = event->position();
    if (freeform_gesture_->color) freeform_color_mode(event->modifiers(), event->position());
    freeform_updates_.offer(event->position()); event->accept(); return;
  }
  if (spatial_view_drag_ || spatial_move_drag_) { spatial_widget_updates_.offer(event->position()); event->accept(); return; }
  if (event->buttons()==Qt::NoButton && spatial_viewport_hover(event->position())) { event->accept(); return; }
  if (event->buttons() == Qt::NoButton) cryptomatte_pick_hover(event->position(), event->modifiers());
  if (spatial_drag_) {
    if (note_navigation_motion(*event)) spatial_updates_.offer(event->position());
    event->accept(); return;
  }
  if (motion_key_drag_) { move_motion_keys(event->position()); event->accept(); return; }
  if (panning_) {
    if (note_navigation_motion(*event)) pan_updates_.offer(event->position());
    event->accept();
    return;
  }
  if (camera_navigation_mode_ != CameraNavigationMode::edit) {
    pointer_view_ = event->position(); event->accept(); return;
  }
  if (!panning_ && dimension_pointer(event->position(), false)) { event->accept(); return; }
  if (fill_pointer(event->position(), 1) || pixel_selection_pointer(event->position(), event->modifiers(), 1)) { event->accept(); return; }
  if (blob_brush_resize_pointer(event->position(), event->modifiers(), 1) || twirl_pointer(event->position(), event->modifiers(), 1)) { event->accept(); return; }
  if ((move_shortcut_held_ && !active_handle_) || move_shortcut_drag_) {
    pointer_view_ = event->position();
    handle_modifiers_ = event->modifiers();
    if (move_shortcut_drag_) gesture_updates_.offer(event->position());
    setCursor(system_cursor(Qt::SizeAllCursor));
    event->accept(); return;
  }
  if (primitive_tool_kind_) {
    pointer_view_ = event->position();
    if (primitive_modifiers_ != event->modifiers()) gesture_updates_.begin_gesture();
    primitive_modifiers_ = event->modifiers();
    if (primitive_press_view_) gesture_updates_.offer(event->position());
    setCursor(system_cursor(Qt::CrossCursor));
    event->accept(); return;
  }
  if (event->buttons() == Qt::NoButton && motion_path_hover(event->position())) { event->accept(); return; }
  if(hinge_drag_){update_hinge_drag(event->position());event->accept();return;}
  if(rig_drag_){rig_drag_->moved=rig_drag_->moved||(event->position()-rig_drag_->press).manhattanLength()>=QApplication::startDragDistance();rig_drag_updates_.offer(event->position());event->accept();return;}
  pointer_view_ = event->position();
  handle_modifiers_ = event->modifiers();
  if (!artistic_text_handle_drag_)
    update_artistic_text_handle_hover(event->position());
  if (stroke_width_drag_) {
    update_stroke_width_drag(event->position(), event->modifiers());
    event->accept();
  }
  else if (gradient_sampling_ && gradient_sampling_->drawing) {
    update_gradient_sample_stroke(event->position());
    event->accept();
  }
  else if (point_cloud_gesture_) {
    offer_point_cloud_pointer(event->position()); event->accept();
  }
  else if (paint_line_resize_) {
    update_paint_line_resize(event->position()); event->accept();
  }
  else if (paint_field_gesture_) {
    add_paint_layer_sample(event->position());
    paint_field_updates_.offer(event->position());
    event->accept();
  }
  else if (pencil_gesture_active_) {
    // Some tablet drivers also send mouse events during pen contact.
    if (!pencil_tablet_gesture_)
      append_pencil_sample(event->position(), 1.0, false);
    event->accept();
  }
  else if (pen_gesture_active_) {
    update_pen_gesture(event->position());
    event->accept();
  }
  else if (artistic_text_handle_drag_) {
    update_artistic_text_handle_drag(event->position());
    event->accept();
  }
  else if (path_segment_drag_) {
    update_path_segment_drag(event->position());
    event->accept();
  }
  else if (focus_drag_) {
    update_focus_handle_drag(event->position());
    event->accept();
  }
  else if (corner_radius_drag_) {
    update_corner_radius_drag(event->position());
    event->accept();
  }
  else if (path_drag_) {
    update_path_component_drag(event->position());
    event->accept();
  }
  else if (path_gradient_drag_) {
    update_path_gradient_stop_drag(event->position());
    event->accept();
  }
  else if (gradient_tool_draw_) {
    update_gradient_tool_draw(event->position());
    event->accept();
  }
  else if (material_gradient_drag_) {
    update_material_gradient_drag(event->position());
    event->accept();
  }
  else if (active_handle_) {
    update_handle_drag(event->position());
    event->accept();
  }
  else if (text_frame_active_) {
    text_frame_end_ = event->position(); submit_scene(); event->accept();
  }
  else if (shape_builder_tool_active_) {
    const auto world = current_projection().view_to_world(
        {event->position().x(), event->position().y()});
    update_shape_builder_hover(world, event->modifiers().testFlag(Qt::AltModifier));
    event->accept();
  }
  else if (dragging_) { gesture_updates_.offer(event->position()); event->accept(); }
  else if (path_marquee_press_) {
    if ((event->position() - marquee_start_).manhattanLength() >= 3.0) {
      marquee_active_ = true;
      marquee_end_ = event->position();
      submit_scene();
    }
    event->accept();
  }
  else if (marquee_active_) {
    marquee_end_ = event->position(); submit_scene();
  }
  else if (point_cloud_tool_active_ || paint_field_tool_active_) {
    setCursor(system_cursor(Qt::CrossCursor));
    if (!point_cloud_hover_timer_.isActive()) point_cloud_hover_timer_.start();
  } else if (pencil_tool_active_) {
    setCursor(system_cursor(Qt::CrossCursor));
    if ((blob_brush_tool_active_ || twirl_tool_active_) && !point_cloud_hover_timer_.isActive()) point_cloud_hover_timer_.start();
  } else if (pen_tool_active_) {
    pen_hover_view_ = event->position();
    pen_hover_document_revision_ = editor_.session.document().mutation_revision();
    setCursor(system_cursor(Qt::CrossCursor));
    update_pen_snap(event->position(), event->modifiers()); (void)update_path_hover(event->position());
    submit_scene();
  } else if ((text_tool_active_ || artistic_text_tool_active_) &&
             !editor_.session.text_edit()) {
    const bool existing = editable_text_at(event->position()).has_value();
    const bool curve = artistic_text_tool_active_ &&
                       artistic_text_path_at(event->position()).has_value();
    setCursor(system_cursor(existing ? Qt::IBeamCursor
                       : curve ? Qt::PointingHandCursor : Qt::CrossCursor));
    if (snap_preferences_.enabled && snap_preferences_.grid) submit_scene();
  } else {
    update_handle_hover(event->position());
    // A primitive's points are shown but locked under the Node tool.
    if (node_tool_active_ && !hovered_handle_ && hit_node_tool_primitive(event->position()))
      setCursor(system_cursor(Qt::ForbiddenCursor));
    if ((node_tool_active_ && update_path_hover(event->position())) || (snap_preferences_.enabled && snap_preferences_.grid)) submit_scene();
  }
}

namespace {
bool from_stylus(const QMouseEvent& event) {
  const auto* device = event.pointingDevice();
  return device && (device->type() == QInputDevice::DeviceType::Stylus ||
      device->type() == QInputDevice::DeviceType::Airbrush || device->type() == QInputDevice::DeviceType::Puck);
}
}  // namespace

// Wayland can report a stylus side button as a pointer button while the pen
// moves as a tablet: the parked pointer then sends one move back to the press
// point and releases there. Once the pen drives the drag, follow only the pen.
bool ProductCanvas::note_navigation_motion(const QMouseEvent& event) {
  const bool stylus = from_stylus(event);
  if (navigation_stylus_motion_ && !stylus) return false;
  navigation_latest_ = event.position();
  navigation_stylus_motion_ = stylus;
  return true;
}

QPointF ProductCanvas::navigation_release_position(const QMouseEvent& event) const {
  return navigation_stylus_motion_ && !from_stylus(event) ? navigation_latest_ : event.position();
}
void ProductCanvas::mouseReleaseEvent(QMouseEvent* event) {
  vecto::core::interaction_trace("RELEASE", "button=%d x=%.0f y=%.0f", int(event->button()),
      event->position().x(), event->position().y());
  if (zoom_gesture_.pointer(event)) return;
  if (rotate_gesture_.pointer(event)) return;
  if (selection_transform_.pointer(event)) return;
  if (dimension_tool_ && event->button() == Qt::LeftButton && !panning_) { event->accept(); return; }
  if (std::exchange(pencil_tablet_release_, false) && event->button() == Qt::LeftButton) { event->accept(); return; }
  if (panning_ && event->button() == pan_button_) {
    end_pan(event->buttons().testFlag(Qt::LeftButton), navigation_release_position(*event));
    event->accept(); return;
  }
  if (event->button() == Qt::LeftButton &&
      (shift_trace_release(false) || audio_handle_release() || artboard_grid_drag_release())) {
    event->accept();
    return;
  }
  if (freeform_gesture_ && freeform_gesture_->color) {
    if (event->button() == Qt::LeftButton) {
      freeform_gesture_->sample_pressed = false;
      sync_color_key_sampling(vecto::ui::TabletInput::parked_pointer(*event)
          ? mapFromGlobal(QPointF(vecto::ui::TabletInput::cursor_position())) : event->position());
    }
    event->accept(); return;
  }
  if (freeform_gesture_ && event->button() == Qt::LeftButton) {
    finish_freeform_gesture(event->position());
    event->accept(); return;
  }
  if ((spatial_view_drag_ || spatial_move_drag_) && event->button()==Qt::LeftButton) {
    end_spatial_viewport_gesture(event->position()); event->accept(); return;
  }
  if (spatial_drag_ && event->button()==spatial_drag_->button) {
    end_spatial_navigation(navigation_release_position(*event)); event->accept(); return;
  }
  if (event->button() == Qt::LeftButton && motion_key_drag_) {
    finish_motion_keys(event->position()); event->accept(); return;
  }
  if (event->button() != Qt::MiddleButton && (fill_pointer(event->position(), 2, event->button()) || pixel_selection_pointer(event->position(), event->modifiers(), 2, event->button()))) { event->accept(); return; }
  if (event->button() == Qt::LeftButton && ((move_shortcut_held_ && !active_handle_) || move_shortcut_drag_)) {
    handle_modifiers_ = event->modifiers();
    if (move_shortcut_drag_) finish_selection_move(event->position());
    event->accept(); return;
  }
  if (event->button() == Qt::LeftButton && primitive_tool_kind_) {
    finish_primitive_draw(event->position(), event->modifiers());
    event->accept(); return;
  }
  if(rig_drag_&&event->button()==Qt::LeftButton){rig_drag_updates_.flush(event->position());finish_rig_drag(true);event->accept();return;}
  if(hinge_drag_&&event->button()==Qt::LeftButton){update_hinge_drag(event->position());(void)editor_.session.commit_transaction();hinge_drag_.reset();active_snap_.reset();releaseMouse();submit_scene();changed_();event->accept();return;}
  if (event->button() == Qt::LeftButton && stroke_width_drag_) {
    finish_stroke_width_drag(event->position(), event->modifiers());
    event->accept();
  } else if (event->button() == Qt::LeftButton && artistic_text_handle_drag_) {
    finish_artistic_text_handle_drag(event->position());
    event->accept();
  } else if (event->button() == Qt::LeftButton && gradient_sampling_ &&
      gradient_sampling_->drawing) {
    finish_gradient_sample_stroke(event->position());
    releaseMouse(); event->accept();
  } else if (event->button() == Qt::LeftButton && point_cloud_gesture_) {
    point_cloud_updates_.flush(event->position());
    finish_point_cloud_stroke(event->position());
    releaseMouse(); event->accept();
  } else if (event->button() == Qt::LeftButton && paint_line_resize_) {
    paint_line_resize_.reset(); releaseMouse(); event->accept();
  } else if (event->button() == Qt::LeftButton && paint_field_gesture_) {
    finish_paint_field_stroke(event->position()); releaseMouse(); event->accept();
  } else if (event->button() == Qt::LeftButton && path_segment_drag_) {
    finish_path_segment_drag(event->position());
    releaseMouse(); event->accept();
  } else if (event->button() == Qt::LeftButton && (blob_brush_resize_pointer(event->position(), event->modifiers(), 2) || twirl_pointer(event->position(), event->modifiers(), 2))) {
    releaseMouse(); event->accept();
  } else if (event->button() == Qt::LeftButton && pencil_gesture_active_) {
    if (!pencil_tablet_gesture_) {
      finish_pencil_stroke(event->position(), 1.0, false);
      releaseMouse();
    }
    event->accept();
  } else if (event->button() == Qt::LeftButton && pen_gesture_active_) {
    finish_pen_gesture(event->position(), event->modifiers());
    releaseMouse(); event->accept();
  } else if (event->button() == Qt::LeftButton && focus_drag_) {
    update_focus_handle_drag(event->position());
    finish_focus_handle_drag(true);
    releaseMouse(); event->accept();
  } else if (event->button() == Qt::LeftButton && corner_radius_drag_) {
    finish_corner_radius_drag(event->position());
    releaseMouse(); event->accept();
  } else if (event->button() == Qt::LeftButton && path_drag_) {
    finish_path_component_drag(event->position());
    releaseMouse(); event->accept();
  } else if (event->button() == Qt::LeftButton && path_gradient_drag_) {
    finish_path_gradient_stop_drag(event->position());
    releaseMouse(); event->accept();
  } else if (event->button() == Qt::LeftButton && gradient_tool_draw_) {
    finish_gradient_tool_draw(event->position());
    releaseMouse(); event->accept();
  } else if (event->button() == Qt::LeftButton && material_gradient_drag_) {
    finish_material_gradient_drag(event->position());
    releaseMouse(); event->accept();
  } else if (event->button() == Qt::LeftButton && active_handle_) {
    handle_modifiers_ = event->modifiers();
    finish_handle_drag(event->position());
    releaseMouse();
    event->accept();
  } else if (event->button() == Qt::LeftButton && text_frame_active_) {
    const QPointF end = event->position();
    text_frame_active_ = false;
    releaseMouse();
    const auto projection = current_projection();
    const auto start_world = projection.view_to_world(
        {text_frame_start_.x(), text_frame_start_.y()});
    const auto end_world = projection.view_to_world({end.x(), end.y()});
    const auto created = (end - text_frame_start_).manhattanLength() >= 4.0
        ? editor_.creation.create_area_text(start_world, end_world)
        : editor_.creation.create_text(start_world);
    if (!created.ok) { submit_scene(); failed_(QString::fromStdString(created.message)); }
    else {
      text_tool_active_ = true; setCursor(system_cursor(Qt::CrossCursor));
      submit_scene(); sync_text_overlay();
      text_editor_->activateWindow(); text_editor_->raise();
      text_editor_->setFocus(Qt::MouseFocusReason); changed_();
    }
    event->accept();
  } else if (event->button() == Qt::LeftButton && shape_builder_gesture_active_) {
    complete_shape_builder_gesture(false);
    releaseMouse(); event->accept();
  } else if (event->button() == Qt::LeftButton && dragging_) {
    finish_selection_move(event->position());
  } else if (event->button() == Qt::LeftButton && marquee_active_) {
    const bool grabbed_for_path_marquee = path_marquee_press_.has_value();
    finish_marquee(event->position());
    if (grabbed_for_path_marquee) releaseMouse();
    event->accept();
  } else if (event->button() == Qt::LeftButton && path_marquee_press_) {
    finish_pending_path_marquee_click();
    releaseMouse(); event->accept();
  }
}

void ProductCanvas::wheelEvent(QWheelEvent* event) {
  const double steps=event->pixelDelta().isNull()?event->angleDelta().y()/120.:event->pixelDelta().y()/40.;
  const bool editing = camera_navigation_mode_ == CameraNavigationMode::edit;
  if (!hotkeys().gesture(editing ? "CanvasZoom" : "CameraDolly", HotkeyTrigger::wheel,
                         event->modifiers(), navigation_held_keys_)) { event->accept(); return; }
  if (dolly_spatial_viewport(event->position(),std::pow(1.1,-steps))) {
    // The 3D viewport handled the step.
  } else if (!editing) {
    if (steps!=0) (void)dolly_spatial_navigation(event->position(),std::pow(1.1,-steps));
  } else {
    const double factor = event->angleDelta().y() >= 0 ? 1.1 : 1.0 / 1.1;
    set_zoom_scale(zoom_scale() * factor);
  }
  // The 3D dolly does not pass through apply_navigation.
  hold_playback_cache_for_navigation();
  event->accept();
}

std::size_t ProductCanvas::visible_point_marker_count() const {
  const auto overlay=current_renderer_overlay();
  return overlay&&overlay->show_point_cloud&&overlay->point_cloud_points?overlay->point_cloud_points->size():0;
}

void ProductCanvas::notify_value_preview() {
  if (value_previewed) value_previewed();
  else { update_overlays(nullptr, false); submit_scene(); changed_(); }
}

std::optional<core::AppearanceEntrySelection> ProductCanvas::stroke_settings_at_global(QPoint global) const {
  const auto* widget=QApplication::widgetAt(global);
  if(!widget || (widget!=this && !isAncestorOf(widget)))return std::nullopt;
  const auto point=mapFromGlobal(global);if(!rect().contains(point))return std::nullopt;
  const auto projection=current_projection();const auto world=projection.view_to_world({double(point.x()),double(point.y())});
  const auto& document=editor_.session.displayed_document();
  for (const auto* item : editor_.frame.hit_order(world)) {
    if(!editor_.frame.hits(*item,world,3./projection.scale))continue;
    const auto resolve=[&](const auto& entries)->std::optional<core::AppearanceEntrySelection> {
      for(const auto& entry:entries)if(entry.kind==core::AppearanceEntryKind::stroke) {
        const auto has=[&](core::AppearanceTarget target)->std::optional<core::AppearanceEntrySelection> {
          const auto* authored=document.appearance.appearance_entries(target);
          if(authored && std::ranges::find(*authored,entry.entry,&core::AppearanceEntry::id)!=authored->end())return core::AppearanceEntrySelection{target,entry.entry};
          return std::nullopt;
        };
        if(entry.tag) {if(auto target=has({core::AppearanceOwnerKind::style_definition,entry.definition}))return target;}
        else {
          // A stroke a Set Appearance node gave the shape.
          if(const auto styled=graph_appearance_target(*item,core::AppearanceEntryKind::stroke))if(auto target=has(*styled))return target;
          if(auto target=has({core::AppearanceOwnerKind::base,item->owner}))return target;
          if(auto target=has({core::AppearanceOwnerKind::base,item->source}))return target;
        }
      }
      return std::nullopt;
    };
    if(auto target=resolve(item->appearance_program))return target;
    for(const auto& style:item->style_program)if(auto target=resolve(style.entries))return target;
    return std::nullopt; // Do not sample a stroke hidden behind the visible hit.
  }
  return std::nullopt;
}

std::optional<core::Uuid> ProductCanvas::appearance_drop_target_at(
    QPointF point) const {
  const auto projection = current_projection();
  const auto world = projection.view_to_world({point.x(), point.y()});
  for (const auto* item : editor_.frame.hit_order(world)) {
    if (!editor_.frame.hits(*item, world, 3.0 / projection.scale)) continue;
    // DrawItem::owner is the authoritative drawable that produced the pixels.
    // This deliberately avoids selecting the object or redirecting a nested
    // source drop to its outer deformer.
    if (editor_.session.document().appearance.appearance_of(item->owner)) return item->owner;
  }
  return std::nullopt;
}

void ProductCanvas::dragEnterEvent(QDragEnterEvent* event) {
  if (swatch_drag_event(event, false)) return;
  if (resolve_appearance_drag(event->mimeData(), editor_.session.document())) {
    event->setDropAction(Qt::CopyAction);
    event->accept();
    setAccessibleDescription(QStringLiteral(
        "Appearance settings drag; move over a drawable object to apply"));
    return;
  }
  QWidget::dragEnterEvent(event);
}

void ProductCanvas::dragMoveEvent(QDragMoveEvent* event) {
  if (swatch_drag_event(event, false)) return;
  if (resolve_appearance_drag(event->mimeData(), editor_.session.document()) &&
      appearance_drop_target_at(event->position())) {
    event->setDropAction(Qt::CopyAction);
    event->accept();
    return;
  }
  event->ignore();
}

void ProductCanvas::dropEvent(QDropEvent* event) {
  if (swatch_drag_event(event, true)) return;
  const auto* resolved = resolve_appearance_drag(event->mimeData(), editor_.session.document());
  const auto target = resolved ? appearance_drop_entries_at(event->position(), resolved->kind) : std::nullopt;
  if (!resolved || !target) {
    event->ignore();
    failed_(QStringLiteral("Drop Fill or Stroke settings onto a drawable object"));
    return;
  }
  const core::AppearanceEntry source = *resolved;
  const auto result = editor_.appearance.apply_appearance_entry(target->id, source, target->node);
  if (!result.ok) {
    event->ignore();
    failed_(QString::fromStdString(result.message));
    return;
  }
  event->setDropAction(Qt::CopyAction);
  event->accept();
  setAccessibleDescription(source.kind == core::AppearanceEntryKind::fill
      ? QStringLiteral("Fill settings applied")
      : QStringLiteral("Stroke settings applied"));
  submit_scene_and_overlays();
  changed_();
}

}  // namespace vecto::ui::windows
