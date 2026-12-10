#pragma once
#include "../../renderer/skia_appearance_probe.hpp"
#include "vecto/core/point_population.hpp"
#include "async_color_sampling.hpp"
#include "present_retry.hpp"
#include "canvas_label_cache.hpp"
#include "vecto/core/editor_types.hpp"
#include "vecto/core/constraint_commands.hpp"
#include "vecto/core/pixel_selection.hpp"
#include "vecto/core/paint_field_raster.hpp"
#include "vecto/core/pixel_selection_refine_edge.hpp"
#include "vecto/core/motion_path_range.hpp"
#include "vecto/core/corner_pin.hpp"
#include "vecto/core/graph_node_handles.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/shape_builder.hpp"
#include "vecto/geometry/pencil_fit.hpp"
#include "vecto/core/knife.hpp"
#include "vecto/core/pen_input_filter.hpp"
#include "vecto/core/brush_velocity.hpp"
#include "vecto/core/blend_sources.hpp"
#include "vecto/core/physics_evaluation.hpp"
#include "vecto/core/point_cloud.hpp"
#include "vecto/core/grid_warp_animation.hpp"
#include "vecto/core/mobius_deformer.hpp"
#include "vecto/core/procedural_animation.hpp"
#include "vecto/core/radial_deformer.hpp"
#include "vecto/core/path_point_animation.hpp"
#include "vecto/core/snapping.hpp"
#include "vecto/core/perspective.hpp"
#include "vecto/core/transform_prefix_space.hpp"
#include "../numeric_field.hpp"
#include "../../renderer/native_composition_presenter.hpp"
#include "vecto/color/display_transform.hpp"
#include "vecto/color/proof_transform.hpp"
#include "canvas_text_offsets.hpp"
#include "canvas_image_region.hpp"
#include "canvas_text_editor.hpp"
#include "canvas_channel_picker.hpp"
#include "canvas_mode_switch.hpp"
#include "selection_transform_gesture.hpp"
#include "transform_box.hpp"
#include "canvas_zoom_gesture.hpp"
#include "canvas_rotate_gesture.hpp"
#include "canvas_scale_notice.hpp"
#include "playback_output_frames.hpp"
#include "canvas_auto_key_border.hpp"
#include "transparency_background_menu.hpp"
#include "../../application/shape_resize_plan.hpp"
#include "../../application/motion_path_job.hpp"
#include "../../application/recording_path_job.hpp"
#include "../../application/field_heat_map_job.hpp"
#include "../../application/pixel_selection_job.hpp"
#include "pixel_selection_options.hpp"
#include "fill_tool_options.hpp"
#include "parameter_handle_symbols.hpp"
#include "point_distribution_handles.hpp"
#include "cloner_property_defaults.hpp"
#include "canvas_navigation.hpp"
#include "vecto/core/spatial_scene.hpp"
#include "vecto/core/spatial_viewport.hpp"
#include "object_context_menu.hpp"
#include "character_selection_controls.hpp"
#include "appearance_drag_drop.hpp"
#include "latest_pointer_frame_coalescer.hpp"
#include "paint_field_brush.hpp"
#include "vecto/core/rig_weight_mirror.hpp"
#include "vecto/core/rig_weight_paint.hpp"
#include "vecto/core/paint_brush_dabs.hpp"
#include "vecto/core/paint_stroke_worker.hpp"
#include "vecto/core/playback_cache.hpp"
#include <QtCore/QDeadlineTimer>
#include <chrono>
#include "transform_handle_widget.hpp"
#include "primitive_parameter_properties.hpp"
#include "vecto/core/tetromino.hpp"
#include "mixed_value_widgets.hpp"
#include "component_animation_controls.hpp"
#include "color_picker_animation_bindings.hpp"
#include "eyedropper_sampling.hpp"
#include "vecto/application/color_exposure.hpp"
#include "path_point_animation_menu.hpp"
#include <QtCore/QTimer>
#include "native_canvas_geometry.hpp"
#include "../../renderer/hdr_display_mapping.hpp"
#include <QtCore/QSettings>
#include <QtCore/QSet>
#include <QtCore/QMetaObject>
#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonObject>
#include <QtGui/QKeyEvent>
#include <QtGui/QCursor>
#include <QtGui/QDragEnterEvent>
#include <QtGui/QDragMoveEvent>
#include <QtGui/QDropEvent>
#include <QtGui/QInputMethodEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPaintEngine>
#include <QtGui/QPixmap>
#include <QtGui/QResizeEvent>
#include <QtGui/QTabletEvent>
#include <QtGui/QWheelEvent>
#include <QtGui/QWindow>
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QDoubleSpinBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QFrame>
#include <QtWidgets/QMenu>
#include <QtWidgets/QToolButton>
#include <QtCore/QPointer>
#include <QtWidgets/QLabel>
#include <QtWidgets/QWidgetAction>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QRubberBand>
#include <QtWidgets/QWidget>
#include <algorithm>
#include <deque>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <numbers>
#include <map>
#include <memory>
#include <atomic>
#include <optional>
#include <string>
#include <vector>
#include "playback_cache_preferences.hpp"
#include <unordered_set>
#include <unordered_map>
namespace vecto::core {
struct RigJoint;
}

namespace vecto_desktop { class SpectralRefractionQuickBar; }
namespace vecto::core { class AudioProbeWaveformCache; class AudioProbeArcCache; struct AudioProbeSelection; }
namespace vecto::ui::windows {
struct ColorLinkSample;
class FxStagePreview;
class PathTracerController;
class ColorKeySliders;
enum class ColorKeyChannel : std::uint8_t;
enum class ColorKeyDirection;
struct ColorKeySlidersState;
class ColorSetFlash;
class TrackingCanvasGesture;
class CanvasPixelPreview;
class CanvasSeparationPreview;
struct CameraGizmo;
struct FocusHandleDrag;
class ProductCanvas final : public QWidget {
 public:
  FxStagePreview* fx_stage_preview{}; // QObject-owned by this canvas
  void return_to_output_camera();
   const renderer::ParticleViewport& particle_viewport() const noexcept { return particle_viewport_; }
   void set_particle_viewport(renderer::ParticleViewport value);
  struct ProjectView {
    core::CanvasCamera camera;
    bool fitted{true};
    std::shared_ptr<const core::EditorCameraView> spatial_camera;
    core::CanvasViewRotation rotation{};
  };
  [[nodiscard]] ProjectView project_view() const;
  void restore_project_view(const ProjectView& view);
  ProductCanvas(core::EditorServices& editor, std::function<void()> changed,
                 std::function<void(QString)> failed,
                 std::function<void(QString)> status_changed,
                 std::function<void()> artboard_selected, QWidget* parent = nullptr);
  ~ProductCanvas() override;
  void activate_dimension_tool();
  void activate_dimension_pick(std::vector<core::Uuid> owners, bool start);
  QPaintEngine* paintEngine() const override;
#include "product_canvas_tool_api.inc"
#include "product_canvas_pixel_selection_api.inc"
  [[nodiscard]] core::FillMaterialType gradient_tool_type() const;
  [[nodiscard]] std::optional<core::AppearanceEntrySelection>
  gradient_tool_selection() const;
  [[nodiscard]] std::optional<core::FillMaterialIntent> gradient_tool_material() const;
  [[nodiscard]] bool gradient_tool_targets_stroke() const;
  core::ActionResult set_gradient_tool_properties(const core::MaterialProperties& properties,
      std::string label);
  bool set_appearance_tool_selection(std::optional<core::AppearanceEntrySelection> selection);
  void set_gradient_tool_type(core::FillMaterialType type);
  void preview_gradient_tool_type(core::FillMaterialType type);
  void revert_gradient_tool_type_preview();
  void commit_gradient_tool_type_preview(core::FillMaterialType type);
  void cancel_gradient_tool_type_preview();
  [[nodiscard]] bool shape_builder_tool_active() const noexcept;
  [[nodiscard]] core::ShapeBuilderMode shape_builder_mode() const noexcept;
  [[nodiscard]] const core::SnapPreferences& snap_preferences() const noexcept;
  void set_snap_preferences(core::SnapPreferences preferences);
  [[nodiscard]] bool audio_waveforms_visible() const noexcept;
  void set_audio_waveforms_visible(bool visible);
  [[nodiscard]] std::size_t shape_builder_source_count() const noexcept;
  [[nodiscard]] std::size_t shape_builder_region_count() const noexcept;
  [[nodiscard]] const QString& shape_builder_status() const noexcept;
  bool delete_selected_node();
 private:
  struct DimensionTool final {
    std::optional<core::PointAttachment> start, end;
    std::optional<core::AttachmentPoint> hover;
    std::vector<core::Uuid> owners;
    bool pick_start{};
    core::Point pointer;
    std::vector<core::AttachmentPoint> candidates;
    std::uint64_t generation{~std::uint64_t{0}};
  };
  std::optional<DimensionTool> dimension_tool_;
  bool dimension_pointer(QPointF, bool click, Qt::KeyboardModifiers = {});
  [[nodiscard]] renderer::CanvasOverlay dimension_overlay() const;
 public:
  // Reports a point command run on the selected anchors (Pen points bar) and refreshes the
  // canvas point selection, overlays and panels after it.
  void complete_point_command(const core::ActionResult& result);
  void convert_selection_to_curves();
  void convert_selection_glyphs_to_curves();
  void merge_selected_curves();
  void begin_gradient_sampling(const core::AppearanceEntrySelection& selection,
                               int spacing);
  [[nodiscard]] std::optional<core::Uuid>
  object_reference_at_global(QPoint global) const;
  // Pixel Size sampling: the linked image under the point and a square of `size`
  // of its own pixels centred there (no renderer readback).
  [[nodiscard]] std::optional<CanvasImageRegion> image_region_at_global(QPoint global, int size) const;
  // Inspector pick modes (Depth of Field focus pipette): the document point under a global
  // position, and a transient label drawn at a document point (nullopt removes it).
  [[nodiscard]] std::optional<core::Point> document_point_at_global(QPoint global) const;
  void set_probe_label(std::optional<core::Point> at, const QString& text);
  // Constraint target sampling: any object with a transform, including empty Groups.
  [[nodiscard]] std::optional<core::Uuid> constraint_target_at_global(QPoint global) const;
  [[nodiscard]] std::optional<core::AppearanceEntrySelection> stroke_settings_at_global(QPoint global) const;
  // SWATCH-001: the evaluated Fill/Stroke color field painted under a view point
  // (hit test, no renderer readback).
  [[nodiscard]] std::optional<std::pair<core::AnimationPropertyAddress, core::AppearanceEntryKind>>
  color_field_at(QPointF point, bool solid_only = false) const;
  // Ctrl+Alt sampling: the solid Fill/Stroke color a link would share, or why it can't.
  [[nodiscard]] ColorLinkSample color_link_at_global(QPoint global) const;
#include "product_canvas_public_api.inc"
  [[nodiscard]] bool has_material_parameter_mesh() const noexcept;
  // After a committed edit, re-evaluates at Final quality once the document stays
  // unchanged for 500 ms; the commit itself leaves the scene at Preview quality.
  void schedule_final_quality();
  // Shows the committed result of a canvas gesture at Final quality right away.
  void submit_settled_gesture();
  // Asks again for the Final picture whose frame input interrupted, once input has rested.
  void retry_final_refinement();
  void enable_diagnostic_capture(bool enabled) noexcept;
  [[nodiscard]] auto consume_diagnostic_frame() {
    return presenter_.consume_diagnostic_frame();
  }
  [[nodiscard]] bool renderer_healthy() const noexcept;
  [[nodiscard]] bool native_layers_ready(bool settled = true) const;
  [[nodiscard]] std::string native_layers_readiness() const;
  [[nodiscard]] bool source_transform_gizmo_visible() const;
  [[nodiscard]] bool renderer_failed() const noexcept { return !presenter_.last_error().empty(); }
  [[nodiscard]] const auto metrics() const noexcept { return presenter_.metrics(); }
  // Diagnostic only: FIFO completion observation, never a photon timestamp.
  [[nodiscard]] auto presentation_feedback() { return presenter_.poll_presentation_feedback(); }
  void observe_presentation_submissions(std::function<void(std::uint64_t)> observer) { presenter_.observe_presentation_submissions(std::move(observer)); }
  [[nodiscard]] auto renderer_resources(bool app_textures = false) const noexcept { return presenter_.resources(app_textures); }
  [[nodiscard]] const auto& motion_path_diagnostic_job() const noexcept { return motion_path_job_; }
  void begin_motion_path_trace();
  auto end_motion_path_trace() { return motion_path_job_.end_trace(); }
  void submit_motion_path_completion(bool before_widget_paint = false);
  // One-way fixture setup, before measurements: isolate completion delivery.
  void isolate_motion_path_completion_for_evidence(bool polling);
  // Opt-in fixture observer: successful Present return, not DWM display completion.
  std::function<void()> value_previewed;
  // The artboards whose rows are selected in the Object Manager; a drag inside one of
  // them moves them in the artboard grid (product_canvas_artboard_grid.cpp).
  std::function<std::vector<core::Uuid>()> selected_artboards;
  // The renderer stopped presenting (report_failure); without it, the constructor's `failed`.
  std::function<void(QString)> renderer_stopped;
  // Evidence/smoke only: route the presenter's current error as a failure (the production path).
  void report_failure_for_evidence() { report_failure(); }
  std::function<std::vector<core::EffectSelection>(core::EffectType)> spectral_effect_targets;
  std::function<void()> shape_builder_previewed;
  std::function<void()> paste_image_from_clipboard;
  std::function<void(QMenu&)> populate_selection_context_menu;
  // Canvas background "Save Image…" for an artboard at the current frame.
  std::function<void(const core::Uuid&)> save_frame_image;
  // Fill or Stroke entries the hold-C color gesture edits, as the Color panel targets them.
  std::function<std::vector<core::AppearanceEntrySelection>()> color_key_targets;
  std::function<void(std::uint64_t, const renderer::CanvasOverlay&)> motion_path_present_observer;
  std::function<void(std::uint64_t, std::int64_t, std::int64_t, const QJsonObject&, bool)>
      motion_path_completion_observer;
  struct MotionPathRequestMetrics {
    std::uint64_t captures{};
    double capture_ms{};
    double request_poll_ms{};
  };
  void enable_motion_path_diagnostics() noexcept;
  [[nodiscard]] MotionPathRequestMetrics motion_path_request_metrics() const noexcept;
  [[nodiscard]] PointerFrameMetrics pointer_frame_metrics() const noexcept;
  [[nodiscard]] NativeSelectionOverlay& selection_overlay() noexcept;
  [[nodiscard]] QWidget* canvas_mode_control() const noexcept;
  // Keep Children in Place, shown next to the mode switch while the Move tool is active.
  [[nodiscard]] QWidget* keep_children_control() const noexcept;
  // Shows the editor's Keep Children in Place state after a script changed it.
  void sync_keep_children_control();
  // The Channel Picker that takes the mode switch's place for multi-output objects.
  [[nodiscard]] CanvasChannelPicker* canvas_channel_control() const noexcept;
  [[nodiscard]] QWidget* perspective_plane_control() const noexcept;
  [[nodiscard]] std::optional<QRect> transform_handle_geometry(std::size_t index) const;
  [[nodiscard]] std::optional<QRect> bend_strength_handle_geometry() const;
  [[nodiscard]] std::optional<QRect> primitive_parameter_handle_geometry(
      std::size_t index) const;
  [[nodiscard]] std::optional<QRect> field_parameter_handle_geometry(
      std::size_t index) const;
  [[nodiscard]] std::optional<QRect> effect_parameter_handle_geometry(std::size_t index) const;
  // The viewed graph node's handle `index` (procedural-materials.md 6.3), in view coordinates.
  [[nodiscard]] std::optional<QPointF> graph_node_handle_view(std::size_t index) const;
  // A shown Transform FX or Transform node box handle on screen, in the Move tool's order.
  [[nodiscard]] std::optional<QPointF> transform_box_handle_view(std::size_t index) const;
  // The selected fill's gradient start (or move) handle, in view coordinates.
  [[nodiscard]] std::optional<QPointF> material_gradient_handle_view() const;
  [[nodiscard]] std::optional<QRect> extrude_vector_handle_geometry() const;
  [[nodiscard]] std::optional<QRect> maze_endpoint_handle_geometry(bool start) const;
  [[nodiscard]] CanvasTextEditor& text_editor_widget() noexcept;
  [[nodiscard]] bool projection_alignment_valid() const noexcept;
  [[nodiscard]] QPointF view_point_for_world(core::Point world) const noexcept;
  [[nodiscard]] core::Point world_point_for_view(QPointF view) const noexcept;
  // Screen bounding box of a world rectangle; a turned view shows it as a turned quad.
  [[nodiscard]] QRectF view_bounds_for_world(core::Rect world) const noexcept;
  [[nodiscard]] std::optional<core::Uuid> canvas_group_scope() const;
  [[nodiscard]] bool canvas_visible(const core::Document& document, const core::Uuid& owner) const;
  [[nodiscard]] std::optional<core::Uuid> semantic_reference_at(QPointF point) const;
  [[nodiscard]] bool semantic_navigation_press(Qt::MouseButton button, Qt::KeyboardModifiers modifiers) const;
  [[nodiscard]] std::optional<QRectF> artistic_text_handle_geometry(
      bool start) const;
 protected:
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dragMoveEvent(QDragMoveEvent* event) override;
  void dropEvent(QDropEvent* event) override;
#include "product_canvas_widget_events.inc"
  void tabletEvent(QTabletEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;

  void leaveEvent(QEvent* event) override;

  void mouseReleaseEvent(QMouseEvent* event) override;

  void wheelEvent(QWheelEvent* event) override;

  void keyPressEvent(QKeyEvent* event) override;
  void keyReleaseEvent(QKeyEvent* event) override;

  void mouseDoubleClickEvent(QMouseEvent* event) override;

 public:
  std::size_t visible_point_marker_count() const;
  enum class ComponentSelectionAction { all, none, invert };
  bool select_components(ComponentSelectionAction action);
  void show_pattern_selection();
 private:
  renderer::ParticleViewport particle_viewport_;
   QPointer<QWidget> pattern_selection_panel_;
  std::optional<std::vector<core::PathComponentRef>> pattern_selection_preview_;
  void finish_curve_command(const core::ActionResult& result);
  void sync_spectral_refraction_ui();
  void capture_spectral_light(const core::EffectEntry&);
  std::vector<core::AnimationPropertyAddress> spectral_handle_addresses(TransformHandle) const;
  core::EffectProperties spectral_handle_reset_properties(TransformHandle) const;
  bool spectral_handle_sample(core::EffectProperties&, core::Point local);
  void spectral_handle_overlay(renderer::CanvasOverlay&) const;
  std::optional<core::Uuid> spectral_drag_light_;
  vecto_desktop::SpectralRefractionQuickBar* spectral_quick_bar_{};
  bool start_selection_move();
  void notify_value_preview();
  std::vector<std::pair<core::Uuid,renderer::HingeOverlay>> hinge_overlays() const;
  std::vector<core::AnimationPropertyAddress> spring_target_animation_addresses(QPointF) const;
  bool begin_hinge_drag(QPointF, Qt::KeyboardModifiers);
  void update_hinge_drag(QPointF);
  struct HingePivotDrag { int endpoint{}; core::Point start,offset; core::AffineTransform inverse; };
  std::optional<HingePivotDrag> hinge_drag_;
  // Rig glyphs: bones, chain targets and tip-to-target links (product_canvas_rig_interaction.cpp).
  struct RigOverlayItems {
    std::vector<std::pair<core::Uuid, renderer::BoneOverlay>> bones;
    std::vector<std::pair<core::Uuid, renderer::RigTargetOverlay>> targets;
    std::vector<renderer::RigLinkOverlay> links;
  };
  RigOverlayItems rig_overlay_items() const;
  void append_rig_overlay(renderer::CanvasOverlay&) const;
  void append_tracking_overlay(renderer::CanvasOverlay&) const;
  // Clip waveforms along their Curve Probes (product_canvas_audio_waveforms.cpp); one bounded
  // query cache per drawn probe, keyed by probe ID.
  void append_audio_waveforms(renderer::CanvasOverlay&) const;
  bool audio_waveforms_visible_{};
  mutable std::map<std::string, std::shared_ptr<core::AudioProbeWaveformCache>> audio_waveform_caches_;
  mutable bool audio_waveform_retry_{};
  // Start/End/Offset handles of the visible probes (product_canvas_audio_handles.cpp).
  struct AudioHandleDrag;
  std::vector<core::AudioProbeSelection> visible_audio_probes(bool selected_only = false) const;
  core::AudioProbeArcCache& audio_arc_cache(const core::AudioProbeSelection&) const;
  void append_audio_handles(renderer::AudioWaveformOverlay& first_run, const core::AudioProbeSelection&) const;
  bool audio_handle_press(QMouseEvent*);
  bool audio_handle_move(QPointF view);
  bool audio_handle_release();
  mutable std::map<std::string, std::shared_ptr<core::AudioProbeArcCache>> audio_arc_caches_;
  std::shared_ptr<AudioHandleDrag> audio_handle_drag_;
  // Artboard grid drag (product_canvas_artboard_grid.cpp).
  struct ArtboardGridDrag {
    std::vector<core::Uuid> ids;
    core::Uuid pressed;
    QPointF press;
    core::Point grab;                  // pointer from the pressed artboard's corner
    std::optional<core::Uuid> click;   // what a click without dragging selects
    bool moved{};
    std::size_t index{};
  };
  std::optional<ArtboardGridDrag> artboard_grid_drag_;
  bool begin_artboard_grid_drag(QMouseEvent*, core::Point world, const std::optional<core::Uuid>& hit);
  [[nodiscard]] std::size_t artboard_grid_target(core::Point world) const;
  bool artboard_grid_drag_move(QPointF view);
  bool artboard_grid_drag_release();
  void cancel_artboard_grid_drag();
  void append_artboard_grid_overlay(renderer::CanvasOverlay&) const;
  bool tracking_press(QMouseEvent*);
  // Marker drag / box selection (tracking_canvas.cpp); the gesture filters canvas input.
  friend class TrackingCanvasGesture;
  friend class SelectionTransformGesture;
  SelectionTransformGesture selection_transform_{*this};
  friend class CanvasZoomGesture;
  CanvasZoomGesture zoom_gesture_{*this};
  friend class CanvasRotateGesture;
  CanvasRotateGesture rotate_gesture_{*this};
  // The FX stage wipe handles reuse the canvas rotate cursor.
  friend class FxStagePreview;
  // Point selection of a Gaussian Splat with the Pixel Select tool's Rectangle, Ellipse, Lasso
  // and Polygon (gaussian-splats.md section 12): the selected splat object whose points they
  // select, if any; the gesture being drawn (world space); its pointer and key input; Delete on
  // the selected points; and the overlay that marks them and draws the gesture.
  struct SplatPointGesture final {
    core::PixelSelectionShape shape{};
    core::PixelSelectionCombine combine{};
    std::vector<core::Point> points;
    QPointF press_view;
    QPointF last_view;
    bool dragging{};
    bool past_click_tolerance{};
  };
  std::optional<SplatPointGesture> splat_gesture_;
  [[nodiscard]] std::optional<core::Uuid> splat_point_focus() const;
  bool splat_point_pointer(QPointF view, Qt::KeyboardModifiers modifiers, int phase, Qt::MouseButton button);
  bool splat_point_key(QKeyEvent* event);
  void finish_splat_point_gesture();
  bool delete_selected_splat_points();
  void append_splat_point_overlay(renderer::CanvasOverlay&) const;
  void tracking_gesture_moved();
  void tracking_gesture_finished(bool commit);
  TrackingCanvasGesture* tracking_gesture_{};
  bool begin_rig_drag(QPointF, Qt::KeyboardModifiers);
  void update_rig_drag(QPointF);
  void finish_rig_drag(bool commit);
  // Bone `bone`'s tip or base (core::RigJoint without its header).
  struct RigPointId {
    core::Uuid bone;
    bool tip{};
    friend bool operator==(const RigPointId&, const RigPointId&) = default;
  };
  struct RigDrag {
    core::Uuid id;
    core::AffineTransform parent_inverse;  // a control's: world to Null space
    core::Point offset, pivot;
    double angle{}, rotation{}, turn{}, mirror{1};
    bool rotate{};
    // Alt-drag from a joint adds a child Bone of Bone `id` at its tip, or at its base with
    // `extrude_base`, once the pointer leaves `press` (view). A drawn
    // Bone (Objects › Rig › Bone) starts extruding at the press.
    bool extrude{}, extruding{}, extrude_base{};
    // Setup Mode: Bone `id`'s tip or base joint moves (DrawingLayerCommands::update_rig_joint_move).
    bool joint{}, tip{};
    // The grabbed rig point (a joint, a free tip or a free base), highlighted while dragged.
    std::optional<RigPointId> point;
    // Posing a free tip streams Bone `id`'s Stretch: `parent_inverse` is the Bone's own world
    // inverse, `offset.x` the grab offset along it and `unit` its shown length per Stretch.
    bool stretch{};
    double unit{1};
    // Posing the joint at root Bone `id`'s tip: the root follows it, carrying the limbs
    // there (DrawingLayerCommands::stream_rig_root_follow); `limb` is selected afterwards.
    bool root_follow{};
    core::Uuid limb;
    QPointF press;
    // A joint between Bones selects the Bone starting there on release: always in Setup
    // Mode, after a click (no movement past the drag distance) when posing.
    std::optional<core::Uuid> starts_here;
    bool moved{};
    // A Slider or 2D Region handle: `offset` is the grab point to handle center in
    // Null space, `pivot` the shape's center (the Null's origin).
    std::optional<core::NullDisplayIntent> control;
    // Snapping (snap_rig_point): Shift holds a moved joint, base or target on a horizontal
    // or vertical line through `snap_origin`, where it was grabbed. `snap_excluded` is what
    // the drag carries with it, which must not attract it.
    std::optional<core::Point> snap_origin;
    std::vector<core::Uuid> snap_excluded;
  };
  std::optional<RigDrag> rig_drag_;
  // The dragged rig point `target` (world) after snapping. Shift keeps only the larger axis
  // of its offset from `origin`, as the Move tool does; with `angles` (a drawn Bone's tip
  // around its base) the Angle snap preference turns it in angle steps. Sets active_snap_.
  core::Point snap_rig_point(core::Point target, std::optional<core::Point> origin,
                             const std::vector<core::Uuid>& excluded, bool angles);
  // Rig drags apply only the latest pointer per GUI turn, so a fast pen never queues
  // evaluations (each step re-solves bound meshes).
  LatestPointerFrameCoalescer rig_drag_updates_{this, [this](QPointF view) { if (rig_drag_) update_rig_drag(view); }};
  // Objects › Rig › Bone waits for a drag on the canvas that draws the Bone, inserted
  // with this creation mode (product_canvas_rig_interaction.cpp).
  std::optional<core::CreationMode> bone_draw_mode_;
  bool begin_armed_bone_draw(QPointF view);
  // Mirror Bones' snapping reach: ten logical pixels in world units.
  [[nodiscard]] double snap_distance() const;
  std::optional<std::vector<core::Uuid>> rig_chain_pick_;  // Bones picked so far
  bool handle_rig_chain_pick(QPointF);
  // While the Character section picks (character_edit_state.hpp), a click adds or removes a part.
  bool handle_character_pick(QPointF);
  std::optional<core::Uuid> bone_at(QPointF) const;
  // A grabbable rig point at world `at` of Bone `joint.bone` (based at world `base`): in
  // Setup Mode a joint (DrawingLayerCommands::rig_joints); while posing a Bone's tip, `free`
  // when no Bone is joined there, or the base of a Bone not joined to a parent's tip.
  struct RigPoint {
    RigPointId joint;
    core::Point at, base;
    bool free{};
  };
  std::optional<RigPoint> rig_point_at(QPointF view) const;
  // Hover over the rig point at `view` (none clears it); true while one is hovered (it sets the cursor).
  bool update_rig_point_hover(std::optional<QPointF> view);
  bool begin_rig_point_drag(const RigPoint&, QPointF view);
  std::optional<RigPointId> hovered_rig_point_;
  std::optional<core::RigJoint> rig_joint_at(QPointF) const;
  mutable CanvasLabelCache rig_labels_;  // joint guide labels
  // An inspector pick mode's hover label (Depth of Field focus pipette); one cached image.
  std::optional<std::pair<core::Point, QString>> probe_label_;
  mutable CanvasLabelCache probe_label_image_;
  // Null rig shapes in canvas world coordinates, while View › Helpers is on
  // (product_canvas_null_shapes.cpp); a hit selects the Null itself.
  std::vector<std::pair<core::Uuid, renderer::NullShapeOverlay>> null_shape_items() const;
  std::optional<core::Uuid> null_shape_at(QPointF view) const;
  // Grabbing a Slider or 2D Region handle edits its value (a RigDrag control).
  bool begin_null_control_drag(QPointF view);
  #include "product_canvas_private_methods.inc"
  void append_motion_paths(renderer::CanvasOverlay&) const;
  void append_recording_path(renderer::CanvasOverlay&) const;
  bool recording_path_press(QPointF);
  mutable application::RecordingPathJob recording_path_job_;
  mutable std::optional<renderer::RecordingPathOverlay> recording_path_;
  struct LayoutHandle { core::Point local; std::string property; QString label; double value{}; bool vertical{}, reverse{}, visible{}; };
  std::array<LayoutHandle, 8> layout_handles() const;
  void append_layout_overlay(renderer::CanvasOverlay&) const;
  void append_pattern_overlay(renderer::CanvasOverlay&) const;
  std::optional<TransformHandle> hit_layout_handle(QPointF) const;
  bool begin_layout_handle(TransformHandle, QPointF);
  bool apply_layout_handle(QPointF);
  LayoutHandle layout_drag_;
#include "product_canvas_perspective_declarations.inc"
#include "product_canvas_shift_trace_declarations.inc"
  void configure_motion_path_timer();
  bool motion_path_hover(QPointF);
  struct MotionKeyDrag {
    QPointF origin;
    core::Point world_x, world_y;
    bool active{};
    std::uint64_t session{}, revision{};
    core::Uuid artboard;
    std::vector<core::Uuid> owners;
    std::vector<core::TrackKeyRef> selection, targets, click_selection;
    std::vector<std::pair<core::Uuid,core::MotionPathRange>> ranges;
  };
  std::optional<MotionKeyDrag> motion_key_drag_;
  LatestPointerFrameCoalescer motion_key_updates_{this, [this](QPointF point) { apply_motion_key_sample(point); }};
  bool motion_key_context_valid() const;
  void move_motion_keys(QPointF);
  void apply_motion_key_sample(QPointF);
  void finish_motion_keys(QPointF);
  void cancel_motion_keys(bool notify = true);
  bool motion_hover_active_{};
  bool motion_path_press(QPointF, Qt::KeyboardModifiers);
  mutable application::MotionPathJob motion_path_job_;
  mutable std::optional<std::int32_t> motion_path_capture_frame_;
  mutable std::optional<core::MotionPathRange> motion_path_capture_range_;
  mutable std::vector<std::optional<core::Point>> motion_path_capture_pivots_;
  bool motion_path_diagnostics_enabled_{};
  bool path_tracer_user_enabled_{};
  void initialize_path_tracer();
  bool motion_path_paint_completions_{true};
  mutable MotionPathRequestMetrics motion_path_request_metrics_;
  mutable QTimer motion_path_timer_;
  // Bright Spots report polling (product_canvas_lens_flare.cpp).
  core::Uuid lens_flare_light_effect_{};
  std::uint64_t lens_flare_light_identity_{};
  mutable std::uint64_t lens_flare_spot_key_{};
  mutable int lens_flare_spot_polls_{};
  mutable bool lens_flare_spot_polling_{};
  mutable std::vector<std::shared_ptr<const core::MotionPath>> motion_paths_;
  // Mask mode for selected Mask objects (product_canvas_mask_mode.cpp).
  struct MaskFeatherLayout final {
    bool visible{};
    core::Point local_edge{};
    core::Point world_edge{};
    core::Point world_handle{};
    std::array<core::Point, 4> world_frame{};
    core::AffineTransform world_inverse{};
  };
  [[nodiscard]] bool selected_masks_only() const;
  // Images, video and Paint Layers have no native shape: their box always scales the Transform.
  [[nodiscard]] bool selected_raster_only() const;
  [[nodiscard]] MaskFeatherLayout mask_feather_layout() const;
  [[nodiscard]] std::optional<TransformHandle> hit_mask_feather_handle(QPointF point) const;
  bool begin_mask_feather_drag(TransformHandle handle, QPointF point);
  bool apply_mask_feather_sample(QPointF point);
  [[nodiscard]] std::optional<renderer::CanvasOverlay> mask_feather_overlay() const;
  core::Point mask_feather_edge_{};
  core::AffineTransform mask_feather_inverse_{};
  // Cryptomatte picking in Mask mode: a click on the selected Cryptomatte Masks' layer
  // picks the object under it (Shift adds, Alt removes); hovering previews the click.
  [[nodiscard]] std::vector<core::Uuid> cryptomatte_pick_masks() const;
  bool cryptomatte_pick_press(QPointF point, Qt::KeyboardModifiers modifiers, Qt::MouseButton button);
  void cryptomatte_pick_hover(QPointF point, Qt::KeyboardModifiers modifiers);
  void cryptomatte_pick_cancel();
  std::optional<std::string> cryptomatte_hover_;
  int cryptomatte_hover_pick_{};
  #include "product_canvas_members.inc"
};

}  // namespace vecto::ui::windows

#include "product_canvas_hinges.inc"
#include "product_canvas_public_queries.inc"
#include "product_canvas_mouse_press.inc"
#include "product_canvas_tool_activation.inc"
#include "product_canvas_primitive_creation.inc"
#include "product_canvas_text_interaction.inc"
#include "product_canvas_artistic_text.inc"
#include "product_canvas_primitive_widgets.inc"
#include "product_canvas_primitive_interaction.inc"
#include "product_canvas_effect_handles.inc"
#include "product_canvas_snap_interaction.inc"
#include "product_canvas_transform_includes.inc"
#include "product_canvas_view.inc"
#include "product_canvas_navigation.inc"
#include "product_canvas_selection_interaction.inc"
#include "product_canvas_parent_selection.inc"
#include "product_canvas_appearance_drop.inc"
#include "product_canvas_corner_interaction.inc"
#include "product_canvas_path_interaction.inc"
#include "product_canvas_pencil_interaction.inc"
#include "product_canvas_knife.inc"
#include "product_canvas_stroke_width.inc"
#include "product_canvas_point_cloud_interaction.inc"
#include "product_canvas_paint_field_interaction.inc"
#include "product_canvas_command_search_preview.inc"
#include "product_canvas_renderer_overlay.inc"
#include "product_canvas_field_heat_map.inc"
#include "product_canvas_playback_idle.inc"
#include "product_canvas_layout.inc"
#include "product_canvas_perspective.inc"
#include "product_canvas_plane_picker.inc"
#include "product_canvas_projected_text.inc"
#include "product_canvas_motion_paths.inc"
#include "product_canvas_recording_path.inc"
#include "product_canvas_update_overlays.inc"
#include "product_canvas_gradient_sampler.inc"
#include "product_canvas_gradient_tool.inc"
#include "product_canvas_material_gradient_interaction.inc"
#include "product_canvas_path_gradient_interaction.inc"
#include "product_canvas_shape_builder.inc"
#include "product_canvas_pointer_lifecycle.inc"
#include "product_canvas_key_events.inc"
