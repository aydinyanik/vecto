  struct FreeformContext final {
    GradientTarget target;
    core::FillMaterialIntent material;
    std::shared_ptr<const core::MaterialParameterMesh> mesh;
  };
  // One color the hold-C gesture edits: a solid color, gradient stop or free-form point.
  struct ColorSlot final {
    core::AnimationPropertyAddress address;
    core::Color color;
    double hue{};
    // This slot's entry in color_key_hues_, resolved once per anchor.
    double* remembered_hue{};
    // First slot of this slot's contiguous group (an entry's colors, or one selected free-form point):
    // A desktop sample sets it and shifts the group with it, and neutral colors borrow the group's hue.
    std::size_t reference{};
  };
  struct FreeformGesture final {
    FreeformContext context;
    std::vector<core::FreeformGradientPoint> points;
    std::vector<ColorSlot> color_slots;
    core::Color original_color;
    std::vector<core::Uuid> previous_selection;
    core::Uuid hit;
    std::uint64_t selection_generation{}, session{};
    QPointF anchor;
    core::Point anchor_uv;
    bool color{}, sampling{}, finishing{}, finish_after_sample{};
    bool clone{}, moved{}, transaction{}, open_picker{}, selection_colors{};
    // Session tool state: no transaction or undo step.
    bool brush_color{};
    // Brush ink Color Sets: the ink's swatch before the gesture, whether it sampled the
    // screen (the sample becomes the loose color) and whether Shift adds the result.
    core::Uuid original_swatch;
    bool sampled{}, add_to_set{};
    // Left button or pen held: sample the desktop instead of adjusting.
    bool sample_pressed{};
    std::optional<QCursor> previous_cursor;
    Qt::KeyboardModifiers modifiers;
    // Hold-C tap detection: where and when C went down and the farthest the pointer got.
    // A short press that barely moves cycles the channel instead of adjusting.
    QPointF press_view;
    std::chrono::steady_clock::time_point pressed_at;
    double travel{};
    // The drag direction that raises the channel, read from Settings when C goes down.
    ColorKeyDirection direction{};
    // A drag on the resting sliders rather than a C hold: no canvas grab, tap or sampling.
    bool slider{};
    // The sliders were already resting on screen when C went down: only then does a tap cycle
    // the channel; otherwise it just opens them.
    bool sliders_open{};
  };
  std::optional<FreeformGesture> freeform_gesture_;
  // The channel hold-C adjusts; tapping C cycles it. Kept for the session.
  ColorKeyChannel color_key_channel_{};
  LatestPointerFrameCoalescer freeform_updates_{this, [this](QPointF point) { update_freeform_gesture(point); }};
  std::unique_ptr<ScreenEyedropper> freeform_sampler_;
  QPointer<ColorKeySliders> freeform_hud_;
  // Paint tool Alt+click: samples the screen color under the pointer into the brush ink.
  std::unique_ptr<ScreenEyedropper> paint_color_sampler_;
  void sample_paint_brush_color();
  // X / Shift+X: the Paint Brush's Color Set beside the pointer for a moment.
  QPointer<ColorSetFlash> color_set_flash_;
  void cycle_color_set(int step);
  std::optional<QRgb> freeform_cursor_rgb_;
  QCursor freeform_cursor_;
  QPointer<QWidget> freeform_picker_anchor_;
  QPointer<ColorPickerPopover> freeform_picker_;
  std::unique_ptr<ColorPickerAnimationBindings> freeform_picker_keys_;
  std::optional<core::AppearanceEntrySelection> freeform_picker_target_;
  std::vector<core::FreeformGradientPoint> freeform_picker_points_;
  bool freeform_picker_editing_{};
  application::ColorExposureSession freeform_picker_exposure_;
  // Keeps achromatic colors on their last hue across hold-C gestures. Node-based, so
  // ColorSlot::remembered_hue stays valid while a gesture inserts entries.
  std::unordered_map<std::string, double> color_key_hues_;
  [[nodiscard]] std::optional<FreeformContext> freeform_context() const;
  [[nodiscard]] std::optional<core::Point> freeform_point_world(const FreeformContext&, core::Point uv) const;
  [[nodiscard]] std::optional<core::Point> freeform_point_uv(const FreeformContext&, QPointF view) const;
  [[nodiscard]] core::Uuid freeform_point_hit(const FreeformContext&, QPointF) const;
  [[nodiscard]] std::vector<core::FreeformGradientPoint> freeform_selected_points(const FreeformContext&) const;
  bool append_freeform_overlay(renderer::CanvasOverlay&) const;
  bool begin_freeform_pointer(QPointF, Qt::KeyboardModifiers);
  bool freeform_key(QKeyEvent*, bool press);
  void update_freeform_gesture(QPointF);
  void finish_freeform_gesture(QPointF, bool cancel = false, bool notify = true);
  [[nodiscard]] std::vector<ColorSlot> object_color_slots() const;
  // `slider`: a press on the resting sliders, whose own pointer button is down.
  [[nodiscard]] bool color_key_available(bool slider = false) const;
  [[nodiscard]] bool brush_color_key_available() const;
  void begin_color_gesture(FreeformGesture, const std::string& label, Qt::KeyboardModifiers, QPointF);
  void freeform_color_mode(Qt::KeyboardModifiers, QPointF);
  // The resting sliders after C is released: draggable until the canvas is clicked, scrolled or
  // keyed, or loses focus (product_canvas_color_key_sliders.cpp).
  ColorKeySliders& color_key_hud();
  void persist_color_key_sliders(core::Color current, double hue);
  void dismiss_color_key_sliders();
  bool press_color_key_slider(ColorKeyChannel);
  void drag_color_key_slider(double value);
  void release_color_key_slider();
  [[nodiscard]] std::optional<FreeformGesture> color_key_gesture(std::optional<QPointF> hover, std::string& label,
                                                                 bool slider = false);
  [[nodiscard]] std::vector<core::AnimationSample> color_key_shift(double delta);
  // A short C press that barely moved: it cycles the channel instead of adjusting.
  [[nodiscard]] bool color_key_tap(QPointF) const;
  void cycle_color_key_channel(QPointF);
  void sync_color_key_sampling(QPointF);
  void reanchor_freeform_color(QPointF);
  void update_freeform_color(QPointF);
  [[nodiscard]] bool apply_color_key_values(const std::vector<core::AnimationSample>&);
  [[nodiscard]] core::Color color_key_current(const ColorSlot&) const;
  void freeform_sample_finished(bool);
  void show_freeform_hud();
  [[nodiscard]] ColorKeySlidersState color_key_sliders_state(core::Color current, double hue, ColorKeyDirection) const;
  void open_freeform_picker(QPointF);
  void close_freeform_picker_edit(bool cancel);
  void retire_freeform_editing(bool notify = true);
