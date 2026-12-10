  void activate_text_tool();
  bool begin_text_edit_object(const core::Uuid& owner);
  void activate_artistic_text_tool();
  void activate_node_tool();
  void activate_corner_tool();
  core::ActionResult set_point_keys();
  void activate_pen_tool();
  void activate_pencil_tool();
  void activate_knife_tool();
  // Pencil-gesture tool painting and erasing filled paths; settings are tool state.
  void activate_blob_brush_tool();
  [[nodiscard]] bool blob_brush_tool_active() const noexcept;
  [[nodiscard]] const core::BlobBrushSettings& blob_brush_settings() const noexcept;
  void set_blob_brush_settings(const core::BlobBrushSettings& settings);
  void activate_twirl_tool();
  // Objects › Rig › Bone: the next drag on the canvas draws a Bone (base to tip),
  // inserted with `mode`; Escape or another tool cancels.
  void arm_bone_draw(core::CreationMode mode);
  [[nodiscard]] bool bone_draw_armed() const noexcept { return bone_draw_mode_.has_value(); }
  // No drawing or editing tool: the Move / Select tool.
  [[nodiscard]] bool move_tool_active() const noexcept;
  [[nodiscard]] bool twirl_tool_active() const noexcept;
  [[nodiscard]] const core::TwirlSettings& twirl_settings() const noexcept;
  void set_twirl_settings(const core::TwirlSettings& settings);
  [[nodiscard]] bool knife_tool_active() const noexcept;
  [[nodiscard]] double knife_width() const noexcept;
  void set_knife_width(double width) noexcept;
  void activate_stroke_width_tool();
  void activate_shape_builder_tool();
  void activate_gradient_tool();
  void activate_blend_tool();
  void activate_point_cloud_tool();
  [[nodiscard]] bool point_cloud_tool_active() const noexcept;
  [[nodiscard]] const core::PointCloudBrushSettings& point_cloud_brush() const noexcept;
  void set_point_cloud_brush(core::PointCloudBrushSettings settings);
  // The pointer moved onto a bar floating over the canvas: no leave event reaches the
  // canvas, so its brush cursor and Clone Stamp preview must not stay where it was.
  void clear_tool_pointer();
  void activate_paint_field_tool(bool auto_create_layer = false);
  [[nodiscard]] bool paint_field_tool_active() const noexcept;
  // Liquify snapshots of the layers a stroke would change (Paint On included).
  [[nodiscard]] bool has_liquify_snapshot() const;
  [[nodiscard]] bool can_try_another_heal() const;
  void try_another_heal();
  void take_liquify_snapshot();
  void clear_liquify_snapshot();
  void sync_liquify_snapshot_question();
  [[nodiscard]] bool paint_brush_tool_active() const noexcept;
  // The selection paints pixels: a Paint Layer, or a Drawing Layer showing a Paint Layer
  // cel or no drawing at the current frame (Auto-create Cel).
  [[nodiscard]] bool paint_layer_selected() const;
  // Bone Weights: the Paint tool on one selected Weighted Rig Binding paints the
  // picked Bone's weight on the part a stroke starts on (tool state, not authored).
  struct RigWeightTarget { core::Uuid binding; std::optional<core::Uuid> part; std::size_t bone{}; };
  [[nodiscard]] const core::BendIntent* selected_weighted_binding() const;
  [[nodiscard]] std::optional<RigWeightTarget> rig_weight_target() const;
  void set_rig_weight_bone(std::size_t bone);
  void set_rig_weight_part(const core::Uuid& part);
  std::function<void()> point_cloud_brush_changed;
  void activate_blend_spine_pick(core::Uuid blend);
  // Add IK pick mode: click the missing root or end Bone of a chain (Escape cancels).
  void activate_rig_chain_pick();
  void cancel_blend_tool();
  void activate_move_tool(bool toggle = true);
  bool handle_tool_shortcut(QKeyEvent* event);
  void activate_primitive_tool(core::NodeKind kind);
  [[nodiscard]] bool primitive_tool_active() const noexcept;
  [[nodiscard]] bool primitive_draw_active() const noexcept;
  void set_shape_builder_mode(core::ShapeBuilderMode mode);
  [[nodiscard]] bool text_tool_active() const noexcept;
  [[nodiscard]] bool artistic_text_tool_active() const noexcept;
  [[nodiscard]] bool artistic_text_handle_drag_active() const noexcept;
  [[nodiscard]] bool artistic_text_handle_highlighted(bool start) const noexcept;
  core::ActionResult finish_text_edit_for_external_action();
  [[nodiscard]] bool node_tool_active() const noexcept;
  [[nodiscard]] bool corner_tool_active() const noexcept;
  [[nodiscard]] bool pen_tool_active() const noexcept;
  [[nodiscard]] bool pencil_tool_active() const noexcept;
  [[nodiscard]] bool stroke_width_tool_active() const noexcept;
#include "product_canvas_pencil_api.inc"
  [[nodiscard]] bool gradient_tool_active() const noexcept;
  [[nodiscard]] bool blend_tool_active() const noexcept;
