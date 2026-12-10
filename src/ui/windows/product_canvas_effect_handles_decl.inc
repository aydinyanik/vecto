  struct PrimitiveHandleLayout final {
    std::array<core::Point, 7> local_points{};
    std::size_t count{};
    core::Rect local_bounds{};
  };
  struct SelectedGeometry final {
    core::Rect local_bounds{};
    core::AffineTransform world_matrix;
    std::optional<core::ProjectiveTransform> projection;
    [[nodiscard]] core::Point to_world(core::Point point) const;
  };
  struct EffectHandleLayout final {
    std::array<core::Point, 8> world_points{};
    std::array<core::Point, 4> world_quad{};
    core::Rect source_bounds{};
    core::Point world_anchor{};
    std::size_t count{};
    bool shadow{};
    bool projected{};
    bool transition{};
    bool center{};
    bool corner_pin{};
    bool corner_pin_graph{};  // a node graph writes the pin's corners: read-only unless a Surface Pin drives them
    bool transform_box{};  // a Transform FX: the Move tool's box (transform_box_layout), no FX handles
    std::array<TransformHandle,8> handles{};
    core::EffectEntry effect;
    core::EffectSelection selection;
    core::AffineTransform owner_to_world;
  };
  double effect_handle_angle_delta_{}, effect_handle_pointer_angle_{};
  // A surface-driven Corner Pin's corner drag (docs/features/motion-tracking.md 4.8): it edits the
  // corners' placements on the surface, mapped from this frame's pin through the inverse homography.
  struct SurfacePinCornerDrag final {
    core::Uuid owner, tag;  // the graph tag holding the pin
    std::array<core::Uuid, 4> placements{};
    std::array<core::Point, 4> uv{}, placed{};
    core::CornerPinSettings pin{}; // the evaluated pin (its lens maps placements on calibrated footage)
  };
  std::optional<SurfacePinCornerDrag> surface_pin_drag_;
  [[nodiscard]] bool corner_pin_graph_written(const core::EffectSelection&) const;
  [[nodiscard]] std::optional<SurfacePinCornerDrag> surface_pin_corner_drag(const EffectHandleLayout&) const;
  // The Corner Pin branch of a handle sample: fills `properties` (false: nothing to submit, or the
  // surface placements were edited here).
  bool corner_pin_handle_sample(core::EffectProperties& properties, core::Point delta);
  // Animation addresses / Reset of a graph-driven Corner Pin handle (its placements), else none.
  [[nodiscard]] std::optional<std::vector<core::AnimationPropertyAddress>> corner_pin_graph_handle_addresses(TransformHandle) const;
  std::optional<core::ActionResult> reset_corner_pin_graph_handle(TransformHandle);
  // A transform drag on surface-pinned artwork is refused with a status (the surface places it).
  [[nodiscard]] bool refuse_pinned_transform();
  // A graph-driven Envelope's corner handles (product_canvas_envelope_pin_drag.cpp): a Surface Pin's
  // corner drag edits the corner's placement on the surface; any other graph-driven Envelope is read-only.
  struct EnvelopePinDrag final {
    core::Uuid owner, tag;  // the graph tag holding the pin (on the Envelope)
    std::array<core::Uuid, 4> placements{};
    std::array<core::Point, 4> uv{}, placed{};  // placements and the evaluated corners (Envelope local)
  };
  std::optional<EnvelopePinDrag> envelope_pin_drag_;
  [[nodiscard]] bool envelope_graph_written(const core::Uuid& envelope) const;
  [[nodiscard]] std::optional<EnvelopePinDrag> envelope_pin_corner_drag(const core::Uuid& envelope) const;
  [[nodiscard]] bool envelope_handles_read_only(const core::Uuid& envelope) const;
  // Starts a deformer handle drag of `envelope` (sets envelope_pin_drag_); false: refused with a status.
  [[nodiscard]] bool begin_envelope_graph_drag(const core::BendIntent& envelope);
  // The Envelope branch of a deformer handle sample (handle `handle_index`, pointer at `sample_local`).
  void envelope_handle_sample(const core::BendIntent& deformer, std::size_t handle_index, core::Point sample_local);
  // Animation addresses / Reset of a graph-driven Envelope handle (its placement), else none.
  [[nodiscard]] std::optional<std::vector<core::AnimationPropertyAddress>> envelope_graph_handle_addresses(
      const core::Uuid& envelope, TransformHandle) const;
  std::optional<core::ActionResult> reset_envelope_graph_handle(const core::Uuid& envelope, TransformHandle);
  [[nodiscard]] static PrimitiveHandleLayout primitive_handle_layout(
      const core::PrimitiveIntent& primitive) noexcept;
  [[nodiscard]] std::optional<core::Point> map_parameter_point_to_world(
      const core::Uuid& source, core::Point local) const noexcept;
  [[nodiscard]] std::optional<core::Point> unmap_parameter_point_from_world(
      const core::Uuid& source, core::Point world, core::Point initial) const noexcept;
  [[nodiscard]] std::optional<core::Point> unmap_parameter_point_from_world(
      const core::Uuid& source, core::Point world) const noexcept;
  [[nodiscard]] std::optional<TransformHandle> hit_primitive_handle(QPointF point) const;
  [[nodiscard]] EffectHandleLayout effect_handle_layout(bool require_parameter_mode = true) const;
  [[nodiscard]] std::optional<TransformHandle> hit_effect_handle(QPointF point) const;
  [[nodiscard]] core::CanvasProjection current_projection() const noexcept;
  // The renderer's unrotated working-image projection (physical working pixels come
  // from world_to_physical). Equals current_projection() while the view is upright;
  // overlay data given in pixels rather than world units must use this one.
  [[nodiscard]] core::CanvasProjection working_projection() const noexcept;
  // World bounds of everything visible in the viewport, also when the view is turned.
  [[nodiscard]] core::Rect visible_world_bounds() const noexcept;
  [[nodiscard]] const core::DrawItem* find_selected_item() const noexcept;
  // The selected item's evaluated Lens Flare draw data for an FX (product_canvas_lens_flare.cpp).
  [[nodiscard]] const core::EvaluatedLensFlare* selected_lens_flare(const core::Uuid& effect) const noexcept;
  // Selects the Lens Flare element whose ghost marker is under `point`; false when none.
  bool select_lens_flare_marker(QPointF point);
  bool select_lens_flare_light(QPointF point);
  [[nodiscard]] std::optional<std::uint64_t> selected_lens_flare_light(const core::Uuid& effect) const noexcept;
  // Bright Spots (LF-4b): the detected spots' markers from the report of the displayed
  // frame (or the newest one), polling briefly until that report arrives.
  void append_lens_flare_spots(renderer::CanvasOverlay&, const core::Uuid& effect, const core::EvaluatedLensFlare&) const;
  [[nodiscard]] std::optional<SelectedGeometry> find_selected_geometry() const noexcept;
  std::optional<SelectedGeometry> find_selected_geometry(const core::Uuid& selected) const noexcept;
  [[nodiscard]] std::optional<core::Uuid> active_nested_edit_target_at(QPointF point) const;
  [[nodiscard]] application::PhysicalSize physical_extent() const noexcept;
  bool preview_physical_extent();
  static std::uint64_t next_epoch() noexcept;
