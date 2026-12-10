  bool swatch_drag_event(QDropEvent* event, bool drop);
  core::ActionResult apply_widget_text_change();
  [[nodiscard]] std::optional<core::Uuid> appearance_drop_target_at(
      QPointF point) const;
  [[nodiscard]] std::optional<core::Uuid> editable_text_at(QPointF point) const;
  bool begin_text_edit_at(QPointF point);
  struct ArtisticTextPathHit final {
    core::Uuid path;
    std::size_t contour{};
    double normalized{};
    core::Point world_tangent{1.0, 0.0};
    bool closed{};
  };
  struct ArtisticTextHandleLayout final {
    core::Point start{};
    core::Point end{};
    core::Point start_curve{};
    core::Point end_curve{};
    core::Point start_tangent{1.0, 0.0};
    core::Point end_tangent{1.0, 0.0};
    std::shared_ptr<const core::CanonicalPath> guide;
    bool valid{};
  };
  void configure_artistic_text_editor_handles();
  core::ActionResult extend_artistic_text_end_to_fit();
  void update_artistic_text_handle_hover(std::optional<QPointF> view);
  [[nodiscard]] bool handle_artistic_text_press(QPointF view);
  [[nodiscard]] std::optional<ArtisticTextPathHit> artistic_text_path_at(
      QPointF view, std::optional<core::Uuid> only_path = std::nullopt) const;
  [[nodiscard]] ArtisticTextHandleLayout artistic_text_handle_layout() const;
  bool begin_artistic_text_handle_drag(QPointF view);
  void update_artistic_text_handle_drag(QPointF view);
  void finish_artistic_text_handle_drag(QPointF view);
  void cancel_artistic_text_handle_drag();

  [[nodiscard]] renderer::CanvasOverlay base_canvas_overlay() const;
  [[nodiscard]] std::optional<renderer::CanvasOverlay> current_renderer_overlay() const;
  void configure_primitive_parameter_widgets(const core::PrimitiveIntent& primitive);

  #include "product_canvas_effect_handles_decl.inc"
  [[nodiscard]] std::optional<core::Uuid> canvas_pick_owner(core::Uuid owner) const;
  struct ParentMarker final {
    core::Uuid owner;
    core::Point world;
    bool selected{};
    bool pickable{};
  };
  [[nodiscard]] std::vector<ParentMarker> empty_parent_markers() const;
  [[nodiscard]] std::vector<core::Uuid> canvas_pick_candidates(QPointF view) const;
  // Artwork is clipped to its artboard when drawn, so canvas selection ignores whatever
  // lies outside that board. An owner without an evaluated artboard is not restricted.
  [[nodiscard]] const core::EvaluatedArtboard* clipping_artboard(const core::Uuid& owner) const;
  [[nodiscard]] bool shown_on_artboard(const core::Uuid& owner, core::Point world) const;
  // `world_bounds` reduced to the part the owner's artboard shows; none when it shows nothing.
  [[nodiscard]] std::optional<core::Rect> bounds_shown_on_artboard(
      const core::Uuid& owner, core::Rect world_bounds) const;
  // After a click selected `object`: selects the Set Appearance node that gave the clicked
  // shape its look (and shows it in the node graph), or drops such a node's selection when
  // the clicked shape has the object's own look.
  void select_graph_appearance_node_at(QPointF view, const core::Uuid& object);
  // The fills and strokes that paint `item`'s `kind`: its Set Appearance node's when one styled
  // that half, or nothing (the owner's own stack applies).
  [[nodiscard]] std::optional<core::AppearanceTarget> graph_appearance_target(
      const core::DrawItem& item, core::AppearanceEntryKind kind) const;
  // Where Fill or Stroke settings dropped at `point` go: the topmost drawable's own stack, or
  // the Set Appearance node that styles that half of the shape under the pointer.
  [[nodiscard]] std::optional<core::AppearanceTarget> appearance_drop_entries_at(
      QPointF point, core::AppearanceEntryKind kind) const;
  [[nodiscard]] SelectedGeometry empty_parent_geometry(const core::ManipulationProxy& proxy) const;
  void include_empty_parent_selection_bounds(const std::vector<core::Uuid>& roots,
      core::Rect& bounds, bool& has_bounds) const;
  bool enter_canvas_group(QPointF view);
  bool leave_canvas_group();
  #include "product_canvas_extrude_layout.inc"
  #include "product_canvas_maze_layout.inc"

  bool begin_selection_move(QPointF view, Qt::KeyboardModifiers modifiers, bool origin_move);
  void move_to(QPointF view);
  void finish_selection_move(QPointF view);
  void cancel_selection_move();
  void cancel_move_shortcut();
  void restore_move_shortcut_cursor();
  std::optional<core::Point> pointer_in_parent(core::Point world) const;
  std::optional<core::Point> pointer_in_parent(
      core::Point world, const core::Document& document) const;

  #include "product_canvas_handle_hit.inc"

  core::Point snap_handle_world(core::Point world, Qt::KeyboardModifiers modifiers,
      std::optional<core::Uuid> excluded = std::nullopt,
      std::optional<core::Point> origin = std::nullopt,
      std::optional<core::Point> guide_direction = std::nullopt);
  [[nodiscard]] std::optional<core::SnapResult> snap_resize_world_point(
      core::Point sample_world, TransformHandle handle) const;
  void begin_handle_drag(TransformHandle handle, QPointF point);
  void apply_handle_sample(QPointF point);

  #include "product_canvas_cursor.inc"

  void report_failure();

  void apply_gesture_sample(QPointF point);

  void finish_marquee(QPointF end);
  void finish_pending_path_marquee_click();
  void sync_primitive_corner_preview();
  [[nodiscard]] const core::PathIntent* corner_edit_path() const;
  [[nodiscard]] const std::vector<core::PathComponentRef>&
  corner_selected_components() const;
  bool convert_corner_preview_to_path();
  // The Node tool shows a selected primitive's outline points read-only: editing them
  // is refused with a question offering Convert to Curves.
  [[nodiscard]] std::optional<core::PathIntent> node_tool_primitive_outline() const;
  [[nodiscard]] bool hit_node_tool_primitive(QPointF view) const;
  bool refuse_primitive_node_edit(QPointF view);
  void sync_primitive_node_question();
