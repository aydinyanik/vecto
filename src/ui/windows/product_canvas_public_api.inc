  [[nodiscard]] double preview_exposure() const noexcept;
  [[nodiscard]] renderer::TransparencyBackground transparency_background() const noexcept;
  [[nodiscard]] bool artboard_bounds_hidden() const noexcept;
  void set_artboard_bounds_hidden(bool hidden);
  // View › Show Tile Repeats: ghosted copies around seamless artboards. View state; never exported.
  [[nodiscard]] bool tile_repeats_visible() const noexcept;
  void set_tile_repeats_visible(bool visible);
  // View › Helpers: Null rig shapes on the canvas. View state; never exported.
  [[nodiscard]] bool helpers_visible() const noexcept;
  void set_helpers_visible(bool visible);
  bool set_preview_exposure(double stops);
  // ICC-002 view state: null presents sRGB. Not document state; never exported.
  bool set_display_transform(std::shared_ptr<const color::DisplayTransform> transform);
  // HDR-001 view state: Auto presents HDR when the display supports it.
  [[nodiscard]] renderer::HdrPreference hdr_preference() const noexcept;
  bool set_hdr_preference(renderer::HdrPreference preference);
  [[nodiscard]] renderer::HdrOutputStatus hdr_status() const;
  // The user's peak (cd/m²) for the monitor showing the canvas, stored per monitor in
  // application settings; none returns to the display's report.
  bool set_hdr_peak_override(std::optional<double> nits);
  // Applies the stored override of the monitor now showing the canvas.
  void sync_hdr_peak_override();
  // ICC-004 view state: soft proof before the display transform; a null LUT is off.
  bool set_proof(color::ProofPresentation proof);
  void set_collision_shapes_visible(bool value);
  [[nodiscard]] bool collision_shapes_visible() const noexcept;
  void set_physics_menu(QMenu* menu);
  void set_constraints_menu(QMenu* menu);
  void set_creation_menu(QMenu* menu);
  void set_image_trace_points_visible(bool value);
  void set_field_heat_map_visible(bool value);
  [[nodiscard]] bool field_heat_map_visible() const noexcept;
  // View > Pixel Preview (OUTPUT-005): canvas-session view state.
  void set_pixel_preview_visible(bool value);
  [[nodiscard]] bool pixel_preview_visible() const noexcept;
  // Separations Preview (pdf-export.md section 5): canvas-session view state.
  [[nodiscard]] CanvasSeparationPreview& separation_preview() noexcept { return *separation_preview_; }
  void set_video_flow_debug(std::uint8_t mode);
  [[nodiscard]] std::uint8_t video_flow_debug() const noexcept;
  void submit_scene(QJsonObject* section_timings = nullptr, bool interaction = true);
  void update_overlays(QJsonObject* section_timings = nullptr, bool submit_if_changed = true);
  // While set, an overlay change queues its submission behind already posted widget
  // repaints. On Windows the GDI flush of those repaints waits for the GPU, so a
  // selection's panels paint first and the canvas frame follows.
  void set_defer_overlay_submit(bool defer) noexcept { defer_overlay_submit_ = defer; }
  void submit_scene_and_overlays(bool interaction = true);
  // A timeline tick: submit_scene(), except while playback waits for the frame it posted.
  void submit_playback_tick();
  // Draws the evaluation thread's newest published frame (step 31; queued by its callback).
  void adopt_published_frame();
  void prepare_motion_paths();
  void set_command_search_preview(std::optional<core::Uuid> id);
  std::function<void(double)> zoomChanged;
  // Display-only view rotation (clockwise degrees) and horizontal mirror about the
  // viewport center. Never saved, undone or animated; the artwork is unchanged.
  [[nodiscard]] static constexpr bool view_rotation_supported() noexcept {
    return renderer::NativeCompositionPresenter::supports_view_rotation();
  }
  [[nodiscard]] core::CanvasViewRotation view_rotation() const noexcept { return view_rotation_; }
  // `settled` is false while a rotate gesture is still dragging.
  void set_view_rotation(core::CanvasViewRotation rotation, bool settled = true);
  void rotate_view_by(double degrees);
  void reset_view_rotation();
  void toggle_view_flip();
  std::function<void(core::CanvasViewRotation)> viewRotationChanged;
  // User-facing zoom is physical display pixels per document unit.
  double zoom_scale() const;
  // The zoom_scale() the zoom readout calls 100 %: the active artboard's Material texture
  // scale, so 100 % shows one texture pixel per monitor pixel (MAT-013); 1 on other boards.
  double zoom_readout_unit() const;
  void fit_canvas();
  void set_zoom_scale(double scale);
  void frame_selected(double maximum_scale = 0);
  void frame_item(const core::Uuid& id);
