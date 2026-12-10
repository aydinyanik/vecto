  enum class PerspectiveGuideParameter { none, extent, height };
  struct PerspectiveHandle {
    core::Point local, world;
    std::vector<std::string> properties;
    std::vector<double> values;
    std::optional<core::ProjectiveTransform> axis_mapping;
    double drag_scale{1.0};
    std::string label;
    bool diamond{};
    PerspectiveGuideParameter guide_parameter{};
  };
  std::optional<core::Uuid> perspective_handle_owner() const;
  bool select_perspective_handle_owner();
  std::vector<PerspectiveHandle> perspective_handles() const;
  void append_perspective_overlay(renderer::CanvasOverlay&) const;
  void append_projected_text_overlay(renderer::CanvasOverlay&) const;
  std::optional<TransformHandle> hit_perspective_handle(QPointF) const;
  bool begin_perspective_handle(TransformHandle, QPointF);
  bool apply_perspective_handle(QPointF);
  void finish_perspective_handle(bool cancel);
  PerspectiveHandle perspective_drag_;
  std::optional<core::SnapResult> perspective_snap(core::SnapQuery) const;
  // Opens the drawing-plane picker at `anchor`.
  void choose_perspective_plane(const QWidget& anchor);
  void initialize_perspective_plane_control();
  void refresh_perspective_plane_control();
  QToolButton* perspective_plane_control_{};
  void cycle_perspective_plane(bool backwards);
  core::Point snap_pencil_on_plane(core::Point screen);
