  void activate_pixel_selection_tool();
  [[nodiscard]] bool pixel_selection_tool_active() const noexcept { return pixel_selection_tool_active_; }
  [[nodiscard]] bool pixel_move_active() const;
  [[nodiscard]] bool pixel_transform_active() const noexcept { return pixel_edit_ && pixel_edit_->transform; }
  [[nodiscard]] const PixelSelectionOptions& pixel_selection_options() const noexcept { return pixel_options_; }
  // Smoke/automation probes: an unapplied selection result is shown, or the worker is busy.
  [[nodiscard]] bool pixel_selection_preview_ready() const noexcept { return pixel_preview_.has_value() && !pixel_job_.busy(); }
  [[nodiscard]] bool pixel_selection_job_busy() const noexcept { return pixel_job_.busy(); }
  // An Object selection is shown (or still being solved) but not applied yet;
  // selection commands such as Refine Edge apply it first.
  [[nodiscard]] bool object_selection_pending() const noexcept {
    return pixel_edit_ && pixel_edit_->refining && !pixel_edit_->transform && (pixel_preview_ || pixel_job_.busy());
  }
  void set_pixel_selection_options(PixelSelectionOptions);
  // Edit › Copy / Cut / Paste with selected pixels (product_canvas_pixel_clipboard.cpp).
  // Copy and Cut act on pixels while a pixel tool (Pixel Select, Paint Brush, Fill)
  // has a selection to act on, and return false otherwise, for an object command.
  bool copy_selected_pixels(bool cut);
  void paste_copied_pixels();
  void pixel_selection_command(const QString& command, int amount = 1);
  // Selection › Selection from Field: the Field's influence becomes the selection
  // on the selected Paint Layer (combined by the bar's Combination), off the UI thread.
  void select_from_field(const core::Uuid& field);
  // Selection › Make Path: the selection's outline as a new path above the layer.
  void make_path_from_selection(double tolerance);
  // Selection › Save Selection… / Load Selection…: named selections kept in the
  // document. `saved` is a saved selection's id or name; failures are reported.
  bool save_pixel_selection(const QString& name);
  bool load_saved_pixel_selection(const QString& saved, core::PixelSelectionCombine combine, bool invert);
  bool delete_saved_pixel_selection(const QString& saved);
  // Load Selection from an object's shape onto the selected Paint Layer (Object
  // Manager thumbnail Ctrl+click and context menu). False when no layer can hold it.
  bool load_layer_selection(const core::Uuid& source, core::PixelSelectionCombine combine, bool invert);
  // Quick Mask (Q): the selected Paint Layer's selection shows as a red overlay
  // and Paint Brush strokes paint it (white selects, black or erasing
  // deselects), each stroke one undo step. Session state, never saved.
  void set_quick_mask(bool enabled);
  [[nodiscard]] bool quick_mask_active() const noexcept { return quick_mask_; }
  // Refine Edge, inline on the Pixel Select bar (product_canvas_pixel_refine.cpp):
  // starts from the targeted layer's active selection, reruns the GPU matte solve
  // live while settings change or the Refine Edge brush paints (Alt erases
  // refinements), and Apply sends the result to the chosen output. Cancel leaves
  // the selection as it was. Settings and output are session tool state.
  bool begin_refine_edge();
  void end_refine_edge(bool apply);
  [[nodiscard]] bool refine_edge_active() const noexcept { return refine_.has_value(); }
  [[nodiscard]] bool refine_edge_busy() const noexcept { return refine_job_.busy(); }
  [[nodiscard]] const core::RefineEdgeSettings& refine_edge_settings() const noexcept { return refine_settings_; }
  void set_refine_edge_settings(core::RefineEdgeSettings);
  [[nodiscard]] core::RefineEdgeOutput refine_edge_output() const noexcept { return refine_output_; }
  void set_refine_edge_output(core::RefineEdgeOutput output) noexcept { refine_output_ = output; }
  // The process GPU's matte solver, shared with automation.
  [[nodiscard]] static core::RefineEdgeMatteSolver refine_edge_solver();
  void begin_pixel_transform(bool pixels, bool duplicate = false);
  void finish_pixel_edit(bool accept);
  bool pixel_selection_key(QKeyEvent*);
  // Content-Aware Fill of the pixel selection; runs in the background and commits
  // as one undo step. The options are remembered for the session.
  void content_aware_fill(const core::ContentFillOptions&);
  void cancel_content_fill();
  [[nodiscard]] bool content_fill_running() const noexcept { return content_fill_.has_value(); }
  [[nodiscard]] const core::ContentFillOptions& content_fill_options() const noexcept { return content_fill_options_; }
  // Fill tool (docs/features/fill.md).
  void activate_fill_tool();
  [[nodiscard]] bool fill_tool_active() const noexcept { return fill_tool_active_; }
  [[nodiscard]] const FillToolOptions& fill_tool_options() const noexcept { return fill_options_; }
  void set_fill_tool_options(FillToolOptions);
  // Absorbs unpainted specks of the fill target into their neighbors' colors.
  void fill_leftovers();
