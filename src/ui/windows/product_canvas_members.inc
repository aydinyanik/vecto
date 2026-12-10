  double preview_exposure_{};
  renderer::HdrPreference hdr_preference_{renderer::HdrPreference::automatic};
  QString hdr_peak_monitor_;  // the monitor whose stored peak override is applied
  std::optional<core::NodeKind> primitive_tool_kind_;
  std::optional<QPointF> primitive_press_view_;
  Qt::KeyboardModifiers primitive_modifiers_{};
  core::Point primitive_start_world_{};
  core::Point snap_primitive_world(QPointF view);
  void begin_primitive_draw(QPointF view, Qt::KeyboardModifiers modifiers);
  void update_primitive_draw(QPointF view);
  void finish_primitive_draw(QPointF view, Qt::KeyboardModifiers modifiers);
  void cancel_primitive_draw();
  void deactivate_primitive_tool();
  bool show_collision_shapes_{};
  QPointer<QMenu> physics_menu_;
  QPointer<QMenu> constraints_menu_;
  QPointer<QMenu> creation_menu_;
  bool show_image_trace_points_{};
  bool show_field_heat_map_{};
  std::unique_ptr<CanvasPixelPreview> pixel_art_preview_;
  std::unique_ptr<CanvasSeparationPreview> separation_preview_;
  std::uint8_t video_flow_debug_{};
  struct FieldHeatMapCaptureKey final {
    std::uint64_t session{}, document{}, scene{}, selection{};
    core::Rect visible_world;
    double frame{};
    std::uint32_t resolution{};
    friend bool operator==(const FieldHeatMapCaptureKey&, const FieldHeatMapCaptureKey&) = default;
  };
  mutable std::optional<FieldHeatMapCaptureKey> field_heat_map_capture_key_;
  mutable application::FieldHeatMapJob field_heat_map_job_;
  mutable QTimer field_heat_map_timer_;
  // The heat map in the last submitted frame.
  mutable std::shared_ptr<const renderer::FieldHeatMapOverlay> field_heat_map_delivered_;
  mutable std::shared_ptr<const core::FieldHeatMap> field_heat_map_pixels_;
  mutable std::shared_ptr<const renderer::FieldHeatMapOverlay> field_heat_map_overlay_;
  mutable std::uint64_t graph_preview_generation_{};
  mutable std::shared_ptr<const core::CanonicalPath> graph_preview_path_;
  void configure_field_heat_map_timer();
  void configure_playback_cache_idle_timer();
  void resume_playback_cache_after_stroke();
  QTimer* playback_cache_idle_timer_{};  // owned by this canvas
  // Last interaction submission; cache filling and cursor-only redraws are excluded.
  QElapsedTimer foreground_submit_;
  QElapsedTimer renderer_recovery_;  // last automatic presenter re-initialization
  QDeadlineTimer playback_cache_settle_{Qt::PreciseTimer};
  // Set by foreground submits; the settled idle tick returns freed heap to the OS once.
  bool heap_trim_pending_{};
  // GPU memory pressure (core::GpuMemoryPressure): the episode this canvas already
  // relieved, since when, whether it then released all caches, and whether it is
  // waiting (cache filling paused) for memory to free up.
  std::uint64_t gpu_memory_relieved_episode_{};
  QElapsedTimer gpu_memory_relief_;
  bool gpu_memory_released_{};
  bool gpu_memory_waiting_{};
  void follow_gpu_memory_pressure(const renderer::PresenterResources& resources);
  void append_field_heat_map(renderer::CanvasOverlay&) const;
  enum class MaterialGradientHandle : std::uint8_t { start, end, center };
  struct GradientTarget final {
    core::AppearanceEntrySelection selection;
    core::Uuid draw_owner;
    core::FillMaterialType type{core::FillMaterialType::solid};
    core::MappingSpace mapping_space{core::MappingSpace::object_bounds};
    core::Rect mapping_bounds{};
    core::AffineTransform mapping_world{};
    std::optional<core::ProjectiveTransform> plane_mapping;
    bool stroke{};
    core::ScalarNoiseMapping noise_mapping{core::ScalarNoiseMapping::object_space};
    core::Uuid drawn;  // DrawItem::owner of the target's pixels: its Corner Pins map the drag
  };
  std::optional<core::AppearanceEntrySelection> appearance_entry_selection_;
#include "product_canvas_freeform_members.inc"
  [[nodiscard]] std::optional<core::AppearanceEntrySelection> appearance_entry_owner(
      const core::DrawItem& draw, const core::EvaluatedAppearanceEntry& entry,
      const core::Uuid& selection_owner) const;
  [[nodiscard]] std::optional<GradientTarget> gradient_target_for(
      const core::DrawItem& draw, const core::Uuid& selection_owner) const;
  [[nodiscard]] const core::EvaluatedAppearanceEntry* material_gradient_entry(
      const core::DrawItem& draw) const;
  [[nodiscard]] std::optional<GradientTarget> selected_gradient_target() const;
  // A selected Rasterize node of an object graph (procedural-materials.md 6.3): its fills'
  // gradient handles sit on the geometry it draws, which these draw items are.
  [[nodiscard]] bool rasterize_member_selected() const;
  [[nodiscard]] const std::vector<core::DrawItem>& gradient_draw_items() const;
  [[nodiscard]] std::optional<GradientTarget> gradient_target_at(QPointF view) const;
  core::ActionResult edit_gradient_tool_type(const core::AppearanceEntrySelection& selection,
      core::FillMaterialType type);
  bool begin_gradient_tool_draw(QPointF view);
  void update_gradient_tool_draw(QPointF view);
  void finish_gradient_tool_draw(QPointF view);
  void cancel_gradient_tool_draw();
  void begin_gradient_sample_stroke(QPointF view);
  void update_gradient_sample_stroke(QPointF view);
  void finish_gradient_sample_stroke(QPointF view);
  void cancel_gradient_sampling();

  [[nodiscard]] std::optional<MaterialGradientHandle>
      hit_material_gradient_handle(QPointF view) const;
  bool begin_material_gradient_drag(QPointF view);
  void update_material_gradient_drag(QPointF view);
  void finish_material_gradient_drag(QPointF view);
  void cancel_material_gradient_drag();
  bool begin_path_gradient_stop_drag(QPointF view);
  void update_path_gradient_stop_drag(QPointF view);
  void finish_path_gradient_stop_drag(QPointF view);
  void cancel_path_gradient_stop_drag();
  bool eventFilter(QObject* watched, QEvent* event) override;
  bool handle_blend_press(QPointF view);
  void finish_parameter_transaction();
  void position_parameter_widgets(core::Point top_left, bool bend,
                                  std::size_t field_count = 3);
  void sync_text_overlay();
  void configure_command_search_preview_timer();
  void initialize();

  struct PathComponentHit final {
    core::Uuid contour;
    core::Uuid anchor;
    core::PathComponent component{core::PathComponent::anchor};
    bool operator==(const PathComponentHit&) const = default;
  };
  [[nodiscard]] std::optional<PathComponentHit> hit_path_component(QPointF view) const;
  // Tracks the anchor or handle under the Node/Pen pointer; true when it changed.
  bool update_path_hover(std::optional<QPointF> view);
  [[nodiscard]] bool pen_should_edit_component(const PathComponentHit& hit) const;
  bool delete_pen_anchor_at(QPointF view);
  struct PathSegmentDrag final {
    core::Uuid owner;
    core::Uuid contour;
    core::Uuid segment;
    double parameter{};
    core::Point last_local{};
    QPointF press_view;
    bool changed{};
    // Local Z of the grabbed point: zero on a Path, the curve's depth there on a 3D Spline.
    double depth{};
  };
  bool begin_path_segment_drag(QPointF view);
  void update_path_segment_drag(QPointF view);
  void finish_path_segment_drag(QPointF view);
  void cancel_path_segment_drag();
  bool begin_path_component_drag(QPointF view, Qt::KeyboardModifiers modifiers = QGuiApplication::keyboardModifiers());
  bool begin_corner_radius_drag(QPointF view);
  void update_corner_radius_drag(QPointF view);
  void finish_corner_radius_drag(QPointF view);
  void cancel_corner_radius_drag();
  void update_path_component_drag(QPointF view);
  void finish_path_component_drag(QPointF view);
  void cancel_path_component_drag();
  void apply_path_node_action(core::PathNodeAction action);
  bool handle_pen_press(QPointF view, Qt::KeyboardModifiers modifiers);
  void begin_pen_gesture(QPointF view);
  void update_pen_gesture(QPointF view);
  void update_pen_snap(QPointF view, Qt::KeyboardModifiers modifiers);
  void finish_pen_gesture(QPointF view, Qt::KeyboardModifiers modifiers);
  void cancel_pencil_tool_state();
  [[nodiscard]] std::optional<core::AppearanceEntrySelection> stroke_width_target_for(
      const core::DrawItem& draw, const core::Uuid& owner) const;
  bool begin_stroke_width_drag(QPointF view, Qt::KeyboardModifiers modifiers);
  void update_stroke_width_drag(QPointF view, Qt::KeyboardModifiers modifiers);
  void finish_stroke_width_drag(QPointF view, Qt::KeyboardModifiers modifiers);
  void cancel_stroke_width_drag();
  bool delete_selected_stroke_width_knot();
  bool append_stroke_width_overlay(renderer::CanvasOverlay& overlay) const;
  bool begin_pencil_stroke(QPointF view, double pressure,
                           bool pressure_available);
  void append_pencil_sample(QPointF view, double pressure,
                            bool pressure_available);
  void finish_pencil_stroke(QPointF view, double pressure,
                            bool pressure_available);
  void cancel_pencil_stroke();
  void configure_point_cloud_flow_timer();
  void offer_point_cloud_pointer(QPointF view);
  [[nodiscard]] std::vector<core::Uuid> point_cloud_hits(QPointF view) const;
  void include_point_cloud_move_bounds(const std::vector<core::Uuid>& roots,
                                       core::Rect& bounds, bool& has_bounds) const;
  bool begin_point_cloud_stroke(QPointF view, Qt::KeyboardModifiers modifiers);
  void update_point_cloud_stroke(QPointF view, bool force_sample = false);
  void finish_point_cloud_stroke(QPointF view);
  void cancel_point_cloud_stroke();
  [[nodiscard]] const core::FieldIntent* selected_paint_field() const;
  [[nodiscard]] const core::PaintLayerIntent* selected_paint_layer() const;
  bool begin_paint_layer_stroke(QPointF view, Qt::KeyboardModifiers modifiers);
  // Clone Stamp: what is added to a brush position at `at` to reach the source,
  // in world units; none until a source is set in this document.
  [[nodiscard]] std::optional<core::Point> clone_stamp_offset(core::Point at) const;
  void set_clone_stamp_source(QPointF view);
  void append_clone_stamp_overlay(renderer::CanvasOverlay& overlay, core::Point center, double radius) const;
  // Sample All Layers: what is drawn below the layer, rendered on its pixel grid
  // as strokes read it; null when nothing is below. `generation` is the scene's
  // before the stroke began, to reuse the last stroke's tiles when unchanged.
  [[nodiscard]] std::shared_ptr<const core::PaintBackdrop> paint_backdrop(
      const core::Uuid& layer, const core::AffineTransform& inverse_world, double density, std::uint64_t generation);
  // Streams the worker's latest tiles, if any, and presents them.
  void pull_paint_layer_stroke();
  // Paint Brush strokes on a Paint Field (product_canvas_paint_field_raster.cpp):
  // the raster a stroke starts from (the Field's values on screen at `level`),
  // writing streamed tiles back into the Field, and the final commit.
  [[nodiscard]] core::PaintTileMap paint_field_raster_source(const core::FieldIntent& field, std::int32_t level,
                                                            const core::AffineTransform& inverse_world) const;
  core::ActionResult stream_paint_field_raster(core::PaintTileMap tiles);
  core::ActionResult finish_paint_field_raster(core::PaintTileMap tiles);
  // Presents again while Paint Layer tiles finish converting to the zoom's level.
  void schedule_paint_refine();
  bool begin_paint_field_stroke(QPointF view, Qt::KeyboardModifiers modifiers);
  void update_paint_field_stroke(QPointF view);
  // A sample of a joined straight line: its pressure is already processed, so the pen filter is skipped.
  struct PaintLineSample final {
    double pressure{1};
    double time{};
    double size{1};  // the brush size factor (Shift+Alt end size)
  };
  void add_paint_layer_sample(QPointF view, std::optional<PaintLineSample> line = std::nullopt);
  [[nodiscard]] bool hold_for_pen_pressure(QPointF view);
  void release_held_pen_sample();
  // Shift-press: lock the drag to an axis, and join a click to where the last stroke ended.
  [[nodiscard]] QPointF lock_paint_axis(QPointF view);
  void join_paint_line(QPointF view);
  // Shows the Rig Bindings over the painted cel at rest unless the brush paints
  // through the pose; returns whether that changed the evaluated scene.
  bool sync_paint_rest_pose();
  std::vector<core::Uuid> paint_rest_bindings_;
  void finish_paint_field_stroke(QPointF view);
  void cancel_paint_field_stroke();
  void paint_field_dab(core::Point local, double pressure);
  void stream_paint_field_gesture();
  bool begin_rig_weight_stroke(QPointF view, Qt::KeyboardModifiers modifiers);
  void add_rig_weight_sample(QPointF view, double pressure);
  void append_rig_weight_mirror_overlay(renderer::CanvasOverlay& overlay) const;
  void finish_rig_weight_stroke();
  void append_paint_field_brush_overlay(renderer::CanvasOverlay& overlay) const;
  [[nodiscard]] std::optional<renderer::PenPreviewOverlay> pen_preview_overlay(
      const core::PathIntent& path, core::AffineTransform world) const;
  void show_context_menu(QPointF view, QPoint global);
  bool show_grid_warp_animation_menu(QPointF view, QPoint global);
  bool show_path_shape_animation_menu(QPointF view, QPoint global);
  bool show_text_geometry_animation_menu(QPointF view, QPoint global);
  std::vector<core::AnimationPropertyAddress> parameter_handle_animation_addresses(
      TransformHandle handle) const;
  bool key_parameter_handle(TransformHandle handle);
  bool show_parameter_handle_animation_menu(QPointF view, QPoint global);
  void show_overlap_menu(QPointF view, QPoint global);
  bool ensure_shape_builder_plan(std::optional<core::Point> world = std::nullopt);
  bool add_shape_builder_source(core::Point world);
  bool begin_shape_builder_gesture(core::Point world, bool subtract);
  void update_shape_builder_hover(core::Point world, bool subtract);
  void clear_shape_builder_hover();
  void complete_shape_builder_gesture(bool canceled);
  void cancel_shape_builder_session();
  void confirm_shape_builder_session();
  [[nodiscard]] const core::ShapeBuilderRegion* shape_builder_hovered_region() const;

  core::EditorServices& editor_;
  std::function<void()> changed_;
  std::function<void(QString)> failed_;
  std::function<void(QString)> status_changed_;
  std::function<void()> artboard_selected_;
  renderer::NativeCompositionPresenter presenter_;
  // Disconnect native lifecycle callbacks before the presenter is destroyed.
  std::unique_ptr<NativeCanvasGeometry> native_geometry_;
  PlaybackOutputFrames output_frames_{editor_};  // output-resolution playback cache frames
  std::optional<renderer::PlaybackOutputTarget> playback_output_target_;  // last published to the presenter
  // HDR-001: picks up output moves and HDR toggles without other repaints.
  QTimer display_output_timer_;
  PresentRetry present_retry_{presenter_, [this] { report_failure(); }, [this] { schedule_paint_refine(); }};
  // Transient 3D path tracer; created by the first toggle, destroyed before presenter_.
  std::unique_ptr<PathTracerController> path_tracer_;
  // 3D Layer bodies of the playback cache frames the Filament viewport renderer draws
  // (playback_layer_fill.hpp; Linux builds with the glTF canvas). Created by the cache idle
  // tick, the only code that needs the type; reset to release its GPU memory at once (path
  // tracer on, hidden canvas) and before presenter_ shuts down.
  std::shared_ptr<class PlaybackLayerFill> playback_layer_fill_;
  std::optional<renderer::CanvasOverlay> last_submitted_overlay_;
  bool defer_overlay_submit_{};
  bool overlay_submit_queued_{};
  void submit_overlay_change(QJsonObject* section_timings);
  // Last evaluation view scale submit_scene() applied; 0 until the first submission.
  double applied_evaluation_view_scale_{};
  // Document session the presenter's retained frames, tiles and caches belong to.
  std::uint64_t presented_document_session_{};
  QTimer resize_commit_timer_;
  QTimer resize_settle_timer_;
  application::PhysicalSize pending_resize_extent_;
  QPointF pan_start_;
  // Latest pan/camera-navigation motion and whether it came from a stylus (see mouseReleaseEvent).
  QPointF navigation_latest_;
  bool navigation_stylus_motion_{};
  Qt::MouseButton pan_button_{Qt::MiddleButton};
  QSet<int> navigation_held_keys_;
  int move_shortcut_key_{};
  bool handle_navigation_shortcut(QKeyEvent*);
  QPointF camera_pan_;
  core::CanvasCamera camera_;
  // Display-only view rotation/mirror about the viewport center (navigation state).
  core::CanvasViewRotation view_rotation_{};
  bool fit_canvas_view_{true};
  void apply_navigation(core::CanvasCamera camera, bool fitted = false);
  // Keeps playback cache filling paused until zooming and panning have rested.
  void hold_playback_cache_for_navigation();
  void begin_pan(QPointF view);
  [[nodiscard]] bool note_navigation_motion(const QMouseEvent& event);
  [[nodiscard]] QPointF navigation_release_position(const QMouseEvent& event) const;
  void update_pan(QPointF view);
  void end_pan(bool keep_capture, QPointF final_view);
  struct SpatialNavigationFocus final { core::Uuid artboard; core::SpatialPoint point; core::CameraView camera; };
  struct SpatialNavigationDrag final {
    core::EditorCameraView start;
    std::shared_ptr<const core::EditorCameraView> previous;
    core::SpatialPoint pivot;
    QPointF pointer;
    bool fly{};
    Qt::MouseButton button{Qt::LeftButton};
    bool pan{};
  };
  std::optional<SpatialNavigationFocus> spatial_focus_;
  // The pivot of the last Frame Selected or axis framing: orbiting from empty space turns around it.
  std::optional<SpatialNavigationFocus> spatial_frame_focus_;
  std::optional<SpatialNavigationDrag> spatial_drag_;
  [[nodiscard]] std::optional<SpatialNavigationFocus> spatial_focus_at(QPointF) const;
  std::optional<core::EditorCameraView> spatial_navigation_view(QPointF);
  bool begin_spatial_navigation(QPointF, Qt::MouseButton = Qt::LeftButton, bool pan = false);
  bool begin_camera_navigation_edit(const core::EditorCameraView&);
  bool apply_camera_navigation_view(core::EditorCameraView);
  void finish_camera_navigation_edit(bool cancel = false);
  std::optional<core::Uuid> camera_navigation_target_;
  void update_spatial_navigation(QPointF);
  void end_spatial_navigation(QPointF, bool cancel = false);
  bool dolly_spatial_navigation(QPointF, double);
  void initialize_camera_navigation();
  void set_camera_navigation_mode(CameraNavigationMode, bool submit = true);
  void toggle_camera_navigation_lock();
  void sync_camera_navigation_document();
  bool camera_navigation_key(QKeyEvent*, bool pressed);
  void stop_camera_flight();
  void advance_camera_flight();
  CameraNavigationMode camera_navigation_mode_{CameraNavigationMode::edit};
  bool camera_navigation_locked_{};
  std::uint64_t camera_navigation_session_{};
  QMenu* camera_navigation_menu_{};
  QAction* camera_edit_action_{};
  QAction* camera_orbit_action_{};
  QAction* camera_fly_action_{};
  // Active Camera (canvas camera menu): one checkable entry per camera of the active
  // artboard plus the implicit front view, rebuilt each time the menu opens.
  QAction* active_camera_end_{};
  QList<QAction*> active_camera_actions_;
  void rebuild_active_camera_actions();
  void set_active_camera(std::optional<core::Uuid> camera);
  QTimer camera_flight_timer_;
  QElapsedTimer camera_flight_clock_;
  std::array<bool, 4> camera_flight_keys_{};
  double camera_flight_speed_{500}; QPointF camera_flight_look_{}; // Look awaiting the next flight tick (degrees).
  LatestPointerFrameCoalescer spatial_updates_{this, [this](QPointF view) { update_spatial_navigation(view); }};
  struct SpatialMoveContext final {
    core::EditorCameraView view;
    core::SpatialPoint pivot;
    core::AffineTransform board_to_world;
    // The gizmo's axes: the artboard's (World) or the active object's own (Local).
    core::SpatialFrame frame{core::kSpatialWorldFrame};
    // Node tool on a 3D Spline: the selected points as the gesture starts, in the
    // spline's local 3D, and the spline's placement. Empty while the gizmo moves objects.
    std::vector<core::Spline3DPointMove> points;
    core::SpatialMatrix points_world;
  };
  struct SpatialMoveDrag final {
    SpatialMoveContext context;
    core::CanvasProjection projection;
    core::AffineTransform world_to_board;
    core::Point start;
    unsigned handle{};
    QPointF pointer;
    Qt::KeyboardModifiers modifiers;
    bool started{};
    // Rotate and Scale: the gizmo as pressed (its center and axes in viewport pixels), the
    // artboard-space rotation axis with its on-screen turn direction, and the unwrapped
    // pointer angle around the center.
    core::SpatialMoveGizmo layout{};
    core::SpatialPoint axis{};
    double turn{1};
    double radians{};
    std::optional<double> pointer_angle;
  };
  struct SpatialViewDrag final {
    core::EditorCameraView start;
    std::shared_ptr<const core::EditorCameraView> previous;
    std::optional<SpatialNavigationFocus> previous_focus;
    core::SpatialBounds bounds;
    core::SpatialPoint pivot;
    core::ViewOrientationGizmo gizmo;
    QPointF pointer;
    core::AffineTransform world_to_board;
    double projection_scale{1};
    core::SpatialViewControl control{};
    bool moved{};
    bool keyed{};  // Started by a held navigation key (1, 2 or 3), not the view gizmo.
  };
  std::optional<SpatialMoveDrag> spatial_move_drag_;
  std::optional<SpatialViewDrag> spatial_view_drag_;
  // Which 3D gizmo shows (transient view state): tapping V, R or S chooses it; holding S or R
  // shows that gizmo only while the key is down.
  core::SpatialGizmoMode spatial_gizmo_mode_{core::SpatialGizmoMode::move};
  std::optional<core::SpatialGizmoMode> spatial_gizmo_held_;
  [[nodiscard]] core::SpatialGizmoMode spatial_gizmo_shown() const noexcept {
    return spatial_gizmo_held_.value_or(spatial_gizmo_mode_);
  }
  void set_spatial_gizmo(core::SpatialGizmoMode);
  // World or Local gizmo axes (transient view state, default World): W while a 3D gizmo shows,
  // or the view gizmo's globe/box button.
  bool spatial_gizmo_local_{};
  void toggle_spatial_gizmo_space();
  // The 3D rail's cogwheel: viewport display settings (3D Particle Display).
  void show_view_settings_menu(QPointF pointer);
  unsigned spatial_move_hover_{};
  core::SpatialViewControl spatial_view_control_hover_{};
  std::optional<core::SpatialPoint> view_orientation_hover_;
  mutable std::uint64_t spatial_visibility_generation_{~std::uint64_t{0}};
  mutable std::uint64_t spatial_visibility_session_{~std::uint64_t{0}};
  mutable core::Uuid spatial_visibility_active_;
  mutable std::optional<core::Uuid> spatial_visibility_board_;
  [[nodiscard]] std::optional<core::CameraView> spatial_editor_view(const core::Uuid&) const;
  [[nodiscard]] std::optional<core::Uuid> spatial_scene_board() const;
  [[nodiscard]] std::optional<core::ViewOrientationGizmo> view_orientation_layout() const;
  [[nodiscard]] std::optional<SpatialMoveContext> spatial_move_context(bool for_move = false) const;
  [[nodiscard]] std::optional<core::SpatialMoveGizmo> spatial_move_layout() const;
  // 3D Splines on the canvas (product_canvas_spline_3d.cpp): the curve as a helper
  // line through the editor camera, point mapping between the spline's local 3D
  // and canvas world, and the gizmo that moves selected points.
  struct Spline3DCanvasMapping;
  [[nodiscard]] std::optional<Spline3DCanvasMapping> spline_3d_canvas_mapping(const core::Uuid& spline) const;
  [[nodiscard]] std::optional<core::Point> map_spline_3d_point_to_world(
      const core::Uuid& spline, core::SpatialPoint local) const noexcept;
  // The local X and Y under canvas-world `world` on the plane local Z = depth.
  [[nodiscard]] std::optional<core::Point> unmap_spline_3d_point_from_world(
      const core::Uuid& spline, core::Point world, double depth) const noexcept;
  // Local Z of a point of the displayed curve: an anchor, or the end of one of its
  // handles. Zero for a Path.
  [[nodiscard]] double curve_component_depth(const core::Uuid& owner, const core::Uuid& anchor,
                                             core::PathComponent component) const noexcept;
  // A point of the displayed curve in canvas world: on a Path's plane, or at a 3D
  // Spline point's local Z. The reverse gives local X and Y on the plane at `depth`.
  [[nodiscard]] std::optional<core::Point> map_curve_point_to_world(
      const core::Uuid& owner, core::Point local, double depth) const noexcept;
  [[nodiscard]] std::optional<core::Point> unmap_curve_point_from_world(
      const core::Uuid& owner, core::Point world, double depth) const noexcept;
  // Whether the anchor has that handle: for a 3D Spline also one that only leaves the plane.
  [[nodiscard]] bool curve_handle_present(const core::Uuid& owner, const core::PathAnchorIntent& anchor,
                                          core::PathComponent handle) const noexcept;
  // The local X and Y of the end of an anchor's handle; the anchor itself for a collapsed handle.
  [[nodiscard]] static core::Point curve_handle_end(const core::PathAnchorIntent& anchor,
                                                    core::PathComponent handle) noexcept;
  // The point of the displayed curve nearest the pointer: where it lies on the
  // curve, where the canvas shows it and its local Z (zero on a Path).
  struct CurveSegmentHit final {
    core::PathSegmentLocation location;
    core::Point world;
    double depth{};
  };
  [[nodiscard]] std::optional<CurveSegmentHit> nearest_curve_segment(const core::PathIntent& path,
                                                                     QPointF view) const;
  void append_spline_3d_shapes(std::vector<std::pair<core::Uuid, renderer::NullShapeOverlay>>& items) const;
  [[nodiscard]] std::optional<SpatialMoveContext> spline_3d_point_move_context() const;
  void update_spline_3d_point_drag(core::SpatialPoint board_delta);
  void append_spatial_viewport_overlay(renderer::CanvasOverlay&) const;
  // Every camera gizmo the 3-D view shows (camera_gizmo_overlay.hpp), unselected and unlabelled.
  [[nodiscard]] std::vector<CameraGizmo> camera_gizmos() const;
  // The focus handle of a selected camera's gizmo: press, drag (Focus distance along the lens
  // axis, streamed like the inspector field), release commits and Esc cancels.
  bool begin_focus_handle_drag(QPointF view);
  void update_focus_handle_drag(QPointF view);
  void finish_focus_handle_drag(bool commit);
  bool spatial_viewport_press(QPointF, Qt::MouseButton, Qt::KeyboardModifiers);
  // `keyed`: a held navigation key started it; the pivot follows the pressed point.
  bool begin_spatial_view_drag(QPointF, core::SpatialViewControl, const core::ViewOrientationGizmo&, bool keyed);
  // A tablet press on a viewport button whose driver mouse press runs the button.
  [[nodiscard]] bool spatial_viewport_pen_click_duplicate(QPointF, Qt::MouseButton) const;
  bool spatial_viewport_hover(QPointF);
  // The 3D path tracer toggle (product_canvas_spatial_viewport.cpp).
  [[nodiscard]] bool path_tracer_available() const;
  void toggle_path_tracer();
  void refresh_path_tracer(bool scene_changed);
  // The scene submit_scene() presents: the published one, minus the 2.5D cards of
  // solids whose traced frame is shown.
  [[nodiscard]] const core::EvaluatedScene& presented_scene();
  bool dolly_spatial_viewport(QPointF, double);
  bool begin_spatial_move(QPointF, unsigned, Qt::KeyboardModifiers);
  void update_spatial_viewport_gesture(QPointF);
  // One sample of a 3D Rotate or Scale drag (product_canvas_spatial_transform.cpp).
  void update_spatial_transform_drag(QPointF);
  void end_spatial_viewport_gesture(QPointF, bool cancel = false);
  bool frame_spatial_selection(std::span<const core::Uuid>, double max_scale = 0);
  LatestPointerFrameCoalescer spatial_widget_updates_{this, [this](QPointF view) { update_spatial_viewport_gesture(view); }};
  LatestPointerFrameCoalescer gesture_updates_;
  LatestPointerFrameCoalescer point_cloud_updates_;
  LatestPointerFrameCoalescer pencil_preview_updates_;
  QTimer point_cloud_flow_timer_;
  QTimer point_cloud_hover_timer_;
  struct CommandSearchPreview final {
    core::Uuid owner;
    bool has_bounds{};
    std::array<core::Point, 4> world_quad{};
    core::Point world_pivot{};
  };
  QTimer command_search_preview_timer_;
  std::optional<CommandSearchPreview> command_search_preview_;
  float command_search_preview_phase_{};
  std::unique_ptr<NativeSelectionOverlay> selection_overlay_;
  QWidget* text_overlay_host_{};
  // Owned here; on Wayland it is parented to the canvas's window (see initialize()).
  QPointer<CanvasTextEditor> text_editor_;
  CanvasModeSwitch* mode_switch_{};
  // Move/Rotate/Scale option beside the mode switch: children stay where they are.
  QCheckBox* keep_children_toggle_{};
  CanvasChannelPicker* channel_picker_{};
  CanvasScaleNotice* scale_notice_{};
  CanvasAutoKeyBorder* auto_key_border_{};
  std::array<QDoubleSpinBox*, 7> parameter_widgets_{};
  AnimationKeyButton* corner_radius_animation_{};
  std::array<AnimationKeyButton*, 4> bend_canvas_animation_{};
  QComboBox* bend_axis_widget_{};
  QCheckBox* corner_shared_limit_{};
  bool updating_overlays_{};
  bool dragging_{};
  bool panning_{};
  bool marquee_active_{};
  struct PathMarqueePress final {
    std::optional<core::Uuid> hit;
    std::optional<core::Uuid> artboard_hit;
    Qt::KeyboardModifiers modifiers{};
  };
  std::optional<PathMarqueePress> path_marquee_press_;
  bool text_frame_active_{};
  bool text_tool_active_{};
  bool artistic_text_tool_active_{};
  struct ArtisticTextHandleDrag final {
    core::Uuid owner;
    bool start{};
    bool inside_text_edit{};
    bool initial_creation{};
    bool moved{};
    double original_start{};
    double original_end{1.0};
    std::size_t original_contour{};
    double original_offset{};
    bool original_flip{};
    double creation_anchor{};
    QPointF press_view;
  };
  std::optional<ArtisticTextHandleDrag> artistic_text_handle_drag_;
  std::optional<bool> artistic_text_hovered_handle_;
  bool artistic_text_object_hovered_{};
  bool node_tool_active_{};
  bool corner_tool_active_{};
  bool corner_shared_limit_enabled_{true};
  bool pen_tool_active_{};
  bool pencil_tool_active_{};
  bool knife_tool_active_{};
  double knife_width_{10.0};
  bool blob_brush_tool_active_{};
  core::BlobBrushSettings blob_brush_{};
  bool blob_brush_erasing_{};
  // Shift-drag smoothing gesture; its timer keeps relaxing while the brush rests.
  bool blob_brush_smoothing_{};
  QTimer blob_brush_smooth_timer_;
  // Pencil and Knife follow the Stabilizer setting; Blob Brush follows the pointer directly.
  [[nodiscard]] bool pencil_stabilizing() const noexcept {
    return !blob_brush_tool_active_ && pencil_stabilizer_enabled_;
  }
  // The press's Ctrl state decides paint or erase for the whole stroke.
  [[nodiscard]] core::BlobBrushSettings blob_brush_stroke_settings();
  struct BlobBrushResize final { QPointF press; double start_size{}; double world_per_pixel{}; };
  std::optional<BlobBrushResize> blob_brush_resize_;
  void append_blob_brush_overlay(renderer::CanvasOverlay& overlay) const;
  // Alt-drag resize and Shift-drag smoothing: phase 0 press, 1 move, 2 release,
  // 3 cancel; true when handled.
  bool blob_brush_resize_pointer(QPointF view, Qt::KeyboardModifiers modifiers, int phase);
  // Twirl shares the Pencil tool family like Blob Brush; its timer keeps turning
  // while the brush rests, at the same rate however often the pointer moves.
  bool twirl_tool_active_{};
  core::TwirlSettings twirl_{};
  bool twirl_gesture_{};
  QTimer twirl_timer_;
  QElapsedTimer twirl_clock_;
  std::optional<BlobBrushResize> twirl_resize_;
  void append_twirl_overlay(renderer::CanvasOverlay& overlay) const;
  // Posed meshes of the shown Mesh Rig Bindings (product_canvas_rig_mesh.cpp), reused while
  // the plan and placement are unchanged.
  mutable std::vector<std::tuple<core::Uuid, std::shared_ptr<const core::PuppetPlan>, core::AffineTransform,
                                 std::shared_ptr<const renderer::RigMeshOverlay>>> rig_mesh_overlays_;
  void append_rig_mesh_overlay(renderer::CanvasOverlay& overlay) const;
  void twirl_step();
  // Same phases as blob_brush_resize_pointer: drag twirls, Alt-drag changes the size.
  bool twirl_pointer(QPointF view, Qt::KeyboardModifiers modifiers, int phase);
  [[nodiscard]] std::vector<core::DrawItem> knife_edit_items() const;
  void append_knife_overlay(renderer::CanvasOverlay& overlay) const;
  void append_tween_match_lines(renderer::CanvasOverlay& overlay) const;
  void select_knife_cutter(QPointF view, Qt::KeyboardModifiers modifiers);
  bool pencil_gesture_active_{};
  bool pencil_tablet_gesture_{};
  // Pen contact awaiting its synthesized mouse press: {pressure, pressure available}.
  std::optional<std::pair<double, bool>> pencil_tablet_press_;
  // The finished pen stroke's synthesized mouse release still has to clear Qt's button state.
  bool pencil_tablet_release_{};
  bool pencil_pressure_available_{};
  double pencil_last_pressure_{1.0};
  core::Point pencil_tilt_;
  double pencil_roll_{};  // barrel roll of the last tablet sample, [-1, 1)
  // Records pencil_tilt_/pencil_roll_ in document axes for the current view rotation.
  void capture_pen_orientation(const QTabletEvent& event);
  core::PenInputFilter pencil_pen_filter_;  // the drawing brush's live pen input processing
  vecto::geometry::PencilSample pencil_input_sample_;
  core::BrushVelocity pencil_speed_;  // the Pencil stroke's pointer speed, for Velocity mappings
  bool pencil_stabilizer_enabled_{true};
  double pencil_lazy_radius_{12.0};
  double pencil_smoothness_{50.0};
  PencilStabilizerMode pencil_stabilizer_mode_{PencilStabilizerMode::rope};
  bool pencil_sculpt_{};
  bool pencil_close_path_{};
  bool point_cloud_tool_active_{};
  core::PointCloudBrushSettings point_cloud_brush_;
  struct PointCloudGesture final {
    core::PointCloudIntent baseline;
    core::PointCloudBrushSettings settings;
    core::AffineTransform inverse_world;
    std::optional<core::ProjectiveTransform> perspective_inverse;
    std::vector<core::Point> stroke;
    std::vector<core::PointCloudPoint> preview_points;
    core::PointCloudStrokeCache stroke_cache;
    std::vector<core::Uuid> generated_ids;
    std::size_t generated_ordinal{};
    std::size_t applied_samples{};
    std::uint64_t preview_generation{};
    QPointF press_view;
    double start_radius{};
    double local_units_per_screen_pixel{};
    std::int32_t seed{};
    bool radius_adjustment{};
  };
  std::optional<PointCloudGesture> point_cloud_gesture_;
  bool paint_field_tool_active_{};
#include "product_canvas_pixel_selection_members.inc"
  bool paint_brush_auto_create_layer_{};
  bool paint_refine_scheduled_{};  // a frame is queued to finish Paint Layer level conversion
  bool lens_fallback_reported_{};  // 3-D artwork drawn without its camera's lens was reported (TRACK-004)
  struct PaintFieldGesture final {
    // Keep queued cache work paused until the stroke is committed or canceled, even between samples.
    std::unique_ptr<core::PlaybackForeground> cache_pause{std::make_unique<core::PlaybackForeground>()};
    core::Uuid field;
    std::optional<core::PaintFieldBrushStroke> stroke; // Empty while Alt-drag resizes.
    PaintFieldBrush brush;
    core::AffineTransform inverse_world;
    QPointF press_view;
    std::optional<core::Point> last_local;
    std::optional<core::Point> grab_previous; // Grab's last pointer position, Field-local.
    double last_pressure{1.0};
    double carry{}; // Path length since the last dab.
    double start_radius{};
    double local_scale{1.0};
    std::array<double, 4> to_world{1.0, 0.0, 0.0, 1.0}; // The Field's local-to-world linear part.
    double world_units_per_screen_pixel{1.0};
    bool radius_adjustment{};
    bool clone_sample{};  // Alt-press in Clone Stamp: stays true until it moves, then it resizes instead
    bool color_sample{};  // Alt-press while painting: a click samples the screen color into the ink, a drag resizes
    std::optional<core::Point> clone_offset;  // A Clone Stamp stroke's offset to its source, world units
    // Liquify tools that keep working at rest repeat their latest dab on the flow timer.
    bool liquify_hold{};
    std::optional<core::PaintDab> liquify_last_dab;
    bool pressure{}; // The stroke began on a pressure-reporting pen.
    // Through Wintab the pen's mouse press can arrive before its first pressure packet.
    // The stroke then holds its first sample until pressure arrives or the wait runs out.
    std::optional<std::chrono::steady_clock::time_point> awaiting_pen;
    std::optional<QPointF> held_pen_view;
    // Paint Layer strokes: the preset-driven dabber on this thread and the
    // full-resolution kernel on a background thread; ops queue without waiting.
    std::unique_ptr<core::PaintStrokeWorker> raster;
    bool quick_mask{};  // the stroke paints the layer's Quick Mask, not its pixels
    // A Paint Brush stroke on a Paint Field paints a raster of its values at grid
    // `field_level` (product_canvas_paint_field_raster.cpp): the tiles it started
    // from and last wrote back, the grid being written and the tiles written.
    bool field_raster{};
    std::int32_t field_level{};
    core::PaintTileMap field_before, field_streamed;
    core::PaintFieldGrid field_grid;
    std::set<core::PaintFieldTileKey> field_written;
    // Spot Healing keeps what it needs to refine the stroke and to run it again.
    bool heal{};
    core::PaintTileMap heal_base;
    core::PaintStrokeSettings heal_settings;
    core::PaintPixelFormat heal_format{core::PaintPixelFormat::rgba8};
    // Paint On Lines & Areas: the drawing's Color layer takes the same dabs.
    core::Uuid companion_field;
    std::unique_ptr<core::PaintStrokeWorker> companion;
    std::unique_ptr<core::PaintBrushDabber> dabber;
    std::vector<core::PaintStrokeOp> pending_ops;
    std::optional<QPointF> last_sample_view;  // last pointer position the dabber took
    std::optional<core::PenInputFilter> pen_filter;  // the preset's live pen processing, from the first sample
    // Shift locks the drag to horizontal or vertical (screen space) from the press,
    // or from where Shift went down mid-stroke; the first move past a few pixels picks the axis.
    bool axis_lock{};
    std::optional<bool> lock_horizontal;
    QPointF lock_origin;  // the press, or where Shift went down during the stroke
    std::optional<core::Point> last_pointer_world;  // the latest sample under the pointer, before card or pose mapping
    // Processed pressures of the latest ~60 ms (time, pressure): a lifting pen fades
    // out there, so the stroke's end pressure for a Shift-click line is their peak.
    std::deque<std::pair<double, double>> recent_ink;
    // A joined line holds the previous stroke's end pressure through the click,
    // until the drag moves on from it.
    std::optional<double> held_pressure;
    double held_size{1};  // the stroke's size factor: a joined line's end size, kept while it drags on
    core::PaintStrokeMode mode{core::PaintStrokeMode::paint};  // the stroke's mode after modifiers
    bool joined{};  // began with a Shift-click line from the last stroke
    double density{1.0};
    // Bone Weights: the stroke over one part of a Weighted Rig Binding. A press on
    // one of its Bones picks that Bone on release unless the pointer moves first.
    std::optional<core::RigWeightStroke> weights;
    core::Uuid weight_part;
    // Mirror: the line dabs reflect across, and a stroke on the part across from this
    // one when the mirrored side is a different part.
    std::optional<core::RigWeightMirror> weight_mirror;
    std::optional<core::RigWeightStroke> mirror_weights;
    core::CornerPinChain weight_pins;  // the pressed item's Corner Pins (as pressed) when they moved the press
    std::optional<std::size_t> pick_bone;
    std::vector<core::Point> pending_rest;  // a pick's samples, painted once it drags
  };
  std::optional<PaintFieldGesture> paint_field_gesture_;
  // A press right after pen hover is the pen's contact even before its pressure arrives.
  void begin_paint_pen_pressure(PaintFieldGesture& gesture) const;
  // Where recent brush strokes ended: a Shift-click on the same target draws a
  // straight line from the newest one still in the undo history, so undoing a
  // misplaced stroke (or line) joins from the stroke before it; Redo restores it.
  struct PaintLineAnchor final {
    core::Uuid target;
    bool quick_mask{};
    core::Point world;
    double pressure{1};
    std::size_t undo_size{};    // the undo depth once its stroke was committed
    core::PaintStrokeMode mode{core::PaintStrokeMode::paint};  // lines join only strokes of the same mode
    double size{1};  // the brush size factor it ended with (a resized line's end)
    std::uint64_t document{};   // the document session it was painted in
  };
  std::vector<PaintLineAnchor> paint_line_anchors_;
  void remember_paint_line_anchor(PaintLineAnchor anchor);
  [[nodiscard]] const PaintLineAnchor* current_paint_line_anchor(core::PaintStrokeMode mode) const;
  // The anchor's layer is what a stroke would paint now (Paint On, Quick Mask, Paint Field).
  [[nodiscard]] bool paint_line_target_current(const PaintLineAnchor& anchor) const;
  void append_paint_line_preview(renderer::CanvasOverlay& overlay, core::Point end, double radius) const;
  // The Shift-click line just drawn: until the history changes, Shift+Alt-drag
  // redraws it with a larger or smaller end.
  struct PaintLineEdit final {
    core::Point end;  // the click, world
    core::PaintStrokeMode mode{core::PaintStrokeMode::paint};
    double end_size{1};
    std::uint64_t history{};  // history_revision right after its stroke
  };
  std::optional<PaintLineEdit> paint_line_edit_;
  struct PaintLineResize final {
    PaintLineEdit line;
    double press_x{};
    double size{1};
  };
  std::optional<PaintLineResize> paint_line_resize_;
  std::optional<double> paint_line_end_size_;  // Shift+Alt: the end size join_paint_line draws with
  bool begin_paint_line_resize(QPointF view, Qt::KeyboardModifiers modifiers);
  void update_paint_line_resize(QPointF view);
  void cancel_paint_line_resize();
  bool redraw_paint_line(double size);
  bool refinement_retry_pending_{};  // retry_final_refinement's timer is running
  bool hold_scene_submits_{};  // set while a line redraw runs: no frame may show it half done
  // Spot Healing: a stroke commits what the canvas already shows, so pen-up never waits.
  // Its full-resolution solve finishes here and joins the same undo step. The last
  // healed stroke stays runnable, so Try Another can replace its result.
  struct HealRun final {
    core::Uuid layer;
    core::PaintTileMap base;      // the layer before the stroke
    core::PaintTileMap shown;     // what the layer holds now
    core::PaintStrokeSettings settings;
    core::PaintPixelFormat format{core::PaintPixelFormat::rgba8};
    std::vector<core::PaintStrokeOp> ops;
  };
  struct PendingHeal final {
    HealRun run;
    std::unique_ptr<core::PaintStrokeWorker> worker;
    std::uint64_t generation{};
  };
  std::optional<PendingHeal> pending_heal_;
  std::optional<HealRun> last_heal_;
  std::uint64_t heal_generation_{};
  void finish_heal_stroke();
  void refine_heal_in_background(HealRun run, std::unique_ptr<core::PaintStrokeWorker> worker);
  void apply_pending_heal(std::uint64_t generation);
  // Waits for a solve still running, so the next stroke starts from its full result.
  void settle_pending_heal();
  // The Clone Stamp source lives in world space, so it survives switching layers.
  // Session state: a tool setting like the brush, never part of the document.
  struct CloneStampSource final {
    core::Point point;  // where Alt-click sampled
    std::optional<core::Point> offset;  // Aligned: fixed by the first stroke after sampling
    std::uint64_t session{};
  };
  std::optional<CloneStampSource> clone_stamp_source_;
  std::vector<core::Uuid> liquify_asked_layers_;  // what the snapshot question last asked about
  // The primitive the Node tool's Convert question is about, and the one it was dismissed for.
  std::optional<core::Uuid> primitive_node_question_owner_;
  std::optional<core::Uuid> primitive_node_question_dismissed_;
  [[nodiscard]] std::vector<core::Uuid> liquify_layers() const;
  // Alt shows where a click samples. Followed from the key itself: on Wayland the
  // application's modifier state only catches up with the next input event.
  bool clone_stamp_alt_{};
  std::optional<RigWeightTarget> rig_weight_target_;
  // Painting a layer changes nothing below it, so its backdrop is kept for the
  // next stroke on the same layer until the scene changes otherwise.
  struct PaintBackdropCache {
    core::Uuid layer;
    core::AffineTransform to_pixel;
    std::uint64_t generation{};
    std::shared_ptr<const core::PaintBackdrop> backdrop;
  };
  std::optional<PaintBackdropCache> paint_backdrop_;
  std::optional<double> paint_field_pressure_; // Latest pen contact pressure, if the device reports it.
  // Last pressure-capable pen event over the canvas with a paint tool, hover included.
  std::chrono::steady_clock::time_point paint_pen_seen_{};
  QTimer paint_field_flow_timer_;
  bool paint_field_flow_connected_{};
  LatestPointerFrameCoalescer paint_field_updates_{this, [this](QPointF view) { update_paint_field_stroke(view); }};
  // High-rate pointers must not render one synchronous frame per pan sample.
  LatestPointerFrameCoalescer pan_updates_{this, [this](QPointF view) { update_pan(view); }};
  struct PointCloudOverlayCache final {
    core::Uuid owner;
    std::uint64_t document_revision{};
    std::uint64_t preview_generation{};
    bool previewing{};
    std::shared_ptr<const std::vector<renderer::PointCloudOverlayPoint>> points;
  };
  mutable PointCloudOverlayCache point_cloud_overlay_cache_;
  bool pencil_gesture_close_path_{};
  core::Point pencil_lazy_view_{};
  core::Point pencil_pointer_view_{};
  core::AffineTransform pencil_view_to_world_;
  std::vector<core::Point> pencil_window_view_;
  std::vector<core::Point> pencil_preview_world_;
  std::vector<renderer::PencilPreviewOverlay> pencil_cleanup_preview_;
  std::vector<core::Uuid> pencil_cleanup_preview_owners_;
  bool gradient_tool_active_{};
  bool stroke_width_tool_active_{};
  struct StrokeWidthDrag final {
    core::Uuid owner;
    core::AppearanceEntrySelection selection;
    core::Uuid knot;
    std::size_t contour{};
    core::AffineTransform world;
    geometry::ArcLengthTable table;
    // 0 edits both widths, +1/-1 lock left/right, 2 moves the knot only.
    int side{};
    std::optional<core::ProjectiveTransform> plane_mapping;
    std::vector<core::PathPressureKnot> pressure_profile;
    core::CornerPinChain pins;  // the pressed item's Corner Pins, as pressed: they map each drag sample
  };
  std::optional<StrokeWidthDrag> stroke_width_drag_;
  std::optional<core::Uuid> selected_stroke_width_knot_;
  bool blend_tool_active_{};
  std::optional<core::Uuid> blend_spine_pick_;
  std::vector<core::Uuid> blend_sources_;
  core::FillMaterialType gradient_tool_type_{core::FillMaterialType::linear_gradient};
  struct GradientTypePreview final {
    core::FillMaterialType original_tool_type{core::FillMaterialType::linear_gradient};
    core::FillMaterialType applied_type{core::FillMaterialType::solid};
    core::FillMaterialType preview_type{core::FillMaterialType::solid};
    std::optional<core::AppearanceEntrySelection> target;
    bool owns_transaction{};
  };
  std::optional<GradientTypePreview> gradient_type_preview_;
  bool shape_builder_tool_active_{};
  bool shape_builder_gesture_active_{};
  bool shape_builder_subtracting_{};
  core::ShapeBuilderMode shape_builder_mode_{core::ShapeBuilderMode::intersect};
  std::optional<core::ShapeBuilderPlan> shape_builder_plan_;
  std::optional<std::size_t> shape_builder_hovered_;
  std::vector<std::size_t> shape_builder_selected_;
  std::vector<std::size_t> shape_builder_stroke_start_;
  QString shape_builder_status_{QStringLiteral("Shape Builder tool")};
  bool pen_gesture_active_{};
  bool pen_close_press_{};
  bool pen_continue_press_{};
  std::optional<core::PathSegmentLocation> pen_insert_press_;
  core::Uuid pen_insert_owner_;
  QPointF pen_press_view_;
  QPointF pen_drag_view_;
  std::optional<QPointF> pen_hover_view_;
  std::uint64_t pen_hover_document_revision_{};
  core::SnappingService snapping_;
  core::SnapPreferences snap_preferences_{};
  // Retain the canvas choice across artboard color/transparent toggles.
  bool light_workspace_background_{};
  bool theme_refresh_pending_{};
  bool hide_artboard_bounds_{true};
  bool tile_repeats_visible_{};
  bool helpers_visible_{true};
  void populate_background_menu(QMenu& menu, QPointF view);
  // The ordinary canvas menu of `top` among the picked `targets` (also the marker menu's Canvas submenu, WRAP-A fix #20).
  void populate_object_canvas_menu(QMenu& menu, QPointF view, core::Uuid top, const std::vector<core::Uuid>& targets,
                                   const std::function<void(QMenu&)>& extras = {});
  std::optional<core::SnapResult> active_snap_;
  std::optional<QPointF> pointer_view_;
  bool syncing_text_{};
  std::optional<TransformHandle> active_handle_;
  std::optional<PathComponentHit> selected_path_component_;
  std::optional<PathComponentHit> hovered_path_component_;
  std::optional<PathComponentHit> path_drag_;
  // An Alt-drag that pulls new symmetric handles out of a point; nothing changes until it moves.
  struct PathPullOut final { QPointF press; bool moved{}; };
  std::optional<PathPullOut> path_pull_out_;
  // Same-side handles of every selected anchor at press; Ctrl rotates/scales them with the dragged one.
  struct PathHandleStart final { core::PathComponentRef target; core::Point anchor; core::Point handle; };
  std::vector<PathHandleStart> path_handle_starts_;
  struct PrimitiveCornerPreview final {
    core::PathIntent path;
    std::vector<core::PathComponentRef> selected;
  };
  std::optional<PrimitiveCornerPreview> primitive_corner_preview_;
  std::optional<PrimitiveCornerPreview> primitive_corner_preview_backup_;
  struct CornerRadiusDrag final {
    core::Uuid owner;
    std::vector<core::Uuid> anchors;
    QPointF press_view;
    core::AffineTransform inverse_world;
    core::Point direction{};
    double start_radius{};
    double maximum_radius{};
    bool shared_limit{true};
    bool converts_primitive{};
    bool changed{};
  };
  std::optional<CornerRadiusDrag> corner_radius_drag_;
  std::shared_ptr<FocusHandleDrag> focus_drag_;
  std::optional<PathSegmentDrag> path_segment_drag_;
  struct PathGradientStopDrag final {
    core::PathGradientStopSelection selection;
    core::Uuid draw_owner;
  };
  std::optional<PathGradientStopDrag> path_gradient_drag_;
  struct MaterialGradientDrag final {
    core::AppearanceEntrySelection selection;
    core::Uuid draw_owner;
    MaterialGradientHandle handle{MaterialGradientHandle::center};
    bool path_gradient{};
  };
  std::optional<MaterialGradientDrag> material_gradient_drag_;
  struct GradientToolDraw final {
    GradientTarget target;
    core::Point start_world{};
    bool changed{};
    core::CornerPinChain pins{};  // the target's Corner Pins as pressed: they map start and end
  };
  std::optional<GradientToolDraw> gradient_tool_draw_;
  std::optional<MaterialGradientHandle> hovered_material_gradient_handle_;
  struct GradientSampling final {
    struct Sample final { double distance{}; CanvasColorSample source; };
    core::AppearanceEntrySelection selection;
    std::uint64_t document_revision{};
    core::SelectionState owner_selection;
    int spacing{12};
    ScreenCaptureHandle screen_dc{};
    ScreenPoint last_screen{};
    double distance{};
    double until_next{};
    std::vector<Sample> samples;
    std::vector<core::Point> world_points;
    bool drawing{};
  };
  std::optional<GradientSampling> gradient_sampling_;
  ScreenColorReadback gradient_sample_readback_;
  core::Point path_drag_offset_{};
  core::Point path_drag_pointer_start_local_{};
  // Local Z of the dragged point: a 3D Spline point moves in the plane at its own depth.
  double path_drag_depth_{};
  std::vector<core::PathComponentMove> path_drag_starts_;
  std::optional<TransformHandle> hovered_handle_;
  QPointF handle_start_view_;
  QPointF handle_last_view_;
  core::CanvasProjection handle_start_projection_;
  core::AffineTransform handle_start_world_inverse_;
  std::optional<core::ProjectiveTransform> handle_plane_forward_, handle_plane_inverse_;
  core::Point handle_start_pointer_local_;
  core::Point corner_pin_grab_offset_world_;
  core::Point handle_start_pointer_parent_;
  std::optional<core::AffineTransform> handle_parent_inverse_;
  core::Point handle_start_local_size_;
  core::Point handle_start_scale_;
  core::TransformIntent handle_start_transform_;
  core::Rect handle_start_bounds_;
  core::Rect handle_start_world_bounds_;
  core::Point handle_opposite_parent_;
  core::Point handle_center_parent_;
  Qt::KeyboardModifiers handle_modifiers_{};
  double handle_start_rotation_{};
  std::optional<core::BendIntent> handle_start_deformer_;
  std::size_t active_deformer_handle_index_{};
  int active_deformer_handle_part_{-1};
  std::optional<core::PrimitiveIntent> handle_start_primitive_;
  std::optional<core::GenerateModifierIntent> handle_start_generate_;
  bool handle_maze_moved_{};
  std::optional<core::PointGenerationIntent> handle_start_distribution_;
  std::optional<core::FieldIntent> handle_start_field_;
  core::AffineTransform handle_start_field_world_;
  std::optional<core::EffectEntry> handle_start_effect_;
  core::Rect handle_start_effect_bounds_{};
  std::optional<core::EffectSelection> handle_start_effect_selection_;
  core::Point handle_pivot_local_{};
  core::Point handle_pivot_parent_{};
  // Rotate-handle drags accumulate per sample so full turns are kept.
  double handle_rotation_radians_{};
  std::optional<double> handle_rotation_pointer_angle_;
  core::Point handle_pivot_world_{};
  core::CanvasResizeMode handle_resize_mode_{core::CanvasResizeMode::shape};
  bool handle_resize_path_{};
  std::optional<core::Point> handle_start_area_text_size_;
  core::Point move_offset_;
  // A move of a fully position-constrained object edits its tag offset instead.
  std::optional<core::ConstraintHandleDrag> move_constraint_drag_;
  // A rotation of a fully rotation-constrained object edits its tag offset instead.
  std::optional<core::ConstraintHandleDrag> rotate_constraint_drag_;
  std::optional<core::ConstraintHandleDrag> scale_constraint_drag_;
  QPointF move_press_view_;
  Qt::KeyboardModifiers move_press_modifiers_;
  bool move_origin_drag_{};
  bool move_drag_started_{};
  core::Point move_start_pointer_world_{};
  core::Point move_start_primary_position_{};
  core::Rect move_start_bounds_world_{};
  core::AffineTransform move_start_world_matrix_{};
  std::vector<core::Point> move_start_baselines_world_;
  std::optional<core::AffineTransform> move_start_parent_inverse_;
  std::optional<core::ProjectiveTransform> move_start_plane_inverse_;
  std::optional<core::ProjectiveTransform> move_start_plane_mapping_;
  bool move_start_valid_{};
  bool move_copy_drag_{};
  bool move_shortcut_held_{};
  bool move_shortcut_used_{};
  bool move_shortcut_drag_{};
  std::optional<QCursor> move_shortcut_cursor_;
  bool handle_copy_drag_{};
  QPointF marquee_start_;
  Qt::KeyboardModifiers marquee_modifiers_{};
  std::vector<core::Uuid> marquee_selection_;
  std::optional<core::Uuid> canvas_group_;
  std::uint64_t canvas_group_session_{};
  QPointF marquee_end_;
  QPointF text_frame_start_;
  QPointF text_frame_end_;
  QPointF last_click_;
  std::vector<core::Uuid> last_candidates_;
  std::size_t overlap_index_{};
  std::atomic<bool> frame_adoption_queued_{};  // an adopt_published_frame() call is queued
  std::uint64_t submitted_frame_generation_{};  // the evaluated frame submit_scene() last showed
