  bool pixel_selection_tool_active_{};
  PixelSelectionOptions pixel_options_;
  // Marquee corners and Polygon Lasso vertices snap like the Pen's anchors when
  // Snapping is on (Snapping menu); `rebuild` refreshes the candidates at a press.
  // Sets active_snap_ and refreshes its feedback.
  core::Point snap_pixel_selection_point(core::Point world, bool rebuild);
  struct PixelEdit final {
    core::PaintLayerIntent source;
    core::PixelMask original;
    core::PixelRect domain;
    core::AffineTransform to_world, from_world;
    std::uint64_t document_session{};
    std::int32_t frame{};
    core::PixelSelectionCombine combine{};
    std::vector<core::Point> points;
    core::AffineTransform matrix, press_matrix, start_matrix;
    core::Point press;
    // Marquee press in view coordinates; until the drag leaves the click
    // tolerance around it, the gesture counts as a click.
    QPointF press_view;
    bool past_click_tolerance{};
    // Shift/Alt still held from the press chose the combine mode; they only
    // constrain (square/circle, from center) after being released and pressed again.
    bool shift_from_press{}, alt_from_press{};
    int handle{-1}; // 0..7 scale, 8 rotate, -1 move
    // Lifted pixels follow `matrix` on the GPU; one merge job runs on apply.
    std::optional<core::PaintTileMap> floating;
    // Tiles the pixels land on; otherwise the source, erased unless duplicating.
    std::optional<core::PaintTileMap> base;
    bool transform{}, pixels{}, duplicate{}, dragging{}, released{}, commit{}, auto_apply{}, preview_pending{}, merged{};
    // Object mode: the prompt refined until Enter, a plain click or a mode change;
    // `included` records whether each prompt point included, newest last.
    application::ObjectSelectionPrompt prompt;
    std::vector<bool> included;
    bool refining{};
    // Object: the hovered object a click landed in, and its prompt point.
    std::optional<core::Point> hover_point;
    core::PixelMask hover_mask;
    // Magnetic Lasso: `points` is the fixed outline, `anchors` index into it and
    // `wire` runs from the last anchor to the snapped pointer. `view_scale` is
    // layer pixels per view pixel at the press.
    std::vector<std::size_t> anchors;
    std::vector<core::Point> wire;
    std::vector<core::Point> trail;  // the pointer's path since the last anchor, which the wire stays near
    std::shared_ptr<const application::EdgeCostMap> edges;
    core::Point wire_target;
    double wire_width{}, view_scale{1};
    // Sample All Layers / Reference Layers: the pixels every mode reads instead
    // of `source`'s own; null for Current Layer.
    std::shared_ptr<const application::SampledPixels> sample;
    // Color Select: per-pixel distances to the sampled colors, reused while only
    // Tolerance, Falloff or Contiguous change. Only the selection worker reads it.
    std::shared_ptr<core::PixelColorDistances> distances;
    std::size_t distance_samples{};  // how many seeds `distances` was built from
    // The options the latest request ran with; live retune reruns the gesture
    // (`retune`, amending its history step) when they change afterwards.
    PixelSelectionOptions ran;
    bool retunable{}, retune{};
    // Color Select: dragging sideways from the press sets Tolerance.
    bool tolerance_drag{};
    double press_tolerance{};
  };
  std::optional<PixelEdit> pixel_edit_;
  // Live retune: the last selection gesture as it ran. While the selection is
  // still its result, changed options rerun it in place as one history step.
  struct PixelRecipe final {
    PixelEdit edit;
    core::PixelMask result;
  };
  std::optional<PixelRecipe> pixel_recipe_;
  bool retune_pixel_selection();
  // The pixels Pixel Select's Sample setting reads for `target`, kept while the
  // sampled artwork, placement and frame are unchanged; null for Current Layer.
  struct PixelSampleCache final {
    core::Uuid target;
    std::int32_t frame{};
    FillSample sample{};
    core::AffineTransform to_pixel;
    core::PixelRect domain;
    std::vector<std::uintptr_t> signature;
    std::shared_ptr<const application::SampledPixels> pixels;
  };
  std::optional<PixelSampleCache> pixel_sample_;
  [[nodiscard]] std::shared_ptr<const application::SampledPixels> pixel_selection_sample(const core::Uuid& target,
                                                                                       core::PixelRect domain);
  // Committed moves keep their pixels floating: while the layer and selection
  // are exactly what the last move produced, the next transform restarts from
  // the pixels before it, so it never picks up the pixels it was dropped on.
  struct PixelFloat final {
    core::PaintLayerIntent source;
    core::PixelMask original, mask;
    core::AffineTransform matrix;
    core::PaintTileMap tiles;
    std::optional<core::PaintTileMap> base;
    std::uint64_t document_session{};
    std::int32_t frame{};
    bool duplicate{};
  };
  std::optional<PixelFloat> pixel_float_;
  std::optional<core::PixelMask> pixel_preview_;
  std::optional<std::pair<QString, int>> pixel_pending_command_;  // waits for an Object selection to apply
  bool pixel_bar_dirty_{};  // the Pixel Select bar refreshes at the end of the next tick
  application::PixelSelectionJob pixel_job_;
  // A running Content-Aware Fill: what it read, so a changed layer discards it.
  struct ContentFill final {
    core::Uuid layer;
    core::PaintTileMap tiles;
    core::PixelMask mask;
    std::uint64_t document_session{};
    bool new_layer{};
    std::optional<core::PaintTileMap> ready;  // computed, waiting to commit
  };
  std::optional<ContentFill> content_fill_;
  core::ContentFillOptions content_fill_options_;
  application::PixelSelectionJob content_fill_job_;
  void poll_content_fill();
  QTimer* pixel_timer_{};
  float pixel_dash_phase_{};
  QElapsedTimer pixel_animation_clock_;
  bool pixel_request_pending_{}, pixel_overlay_dirty_{};
  // Refine Edge session: what it started from, the brush strokes so far (the
  // stroke in progress is folded in on release) and whether Apply waits for its
  // final job. Its result shows through pixel_preview_.
  struct RefineSession final {
    core::PaintLayerIntent source;
    core::PixelMask original, add, erase;
    core::PixelRect domain;
    core::AffineTransform from_world;
    std::uint64_t document_session{};
    std::int32_t frame{};
    std::vector<core::Point> stroke;
    bool painting{}, erasing{}, applying{};
  };
  std::optional<RefineSession> refine_;
  core::RefineEdgeSettings refine_settings_{8, false, 0, 0, 0, 0, 0};
  core::RefineEdgeOutput refine_output_{core::RefineEdgeOutput::selection};
  application::PixelSelectionJob refine_job_;
  bool refine_request_pending_{};
  void request_refine_edge();
  void tick_refine_edge();
  void commit_refine_edge(application::PixelSelectionResult);
  bool refine_edge_pointer(QPointF, Qt::KeyboardModifiers, int phase);
  bool refine_edge_key(int key);
  void deactivate_pixel_selection_tool();
  bool prepare_pixel_edit();
  void tick_pixel_selection();
  void request_pixel_selection();
  void request_pixel_transform();
  void preview_pixel_transform();
  // Quick Mask: the selection as tiles a Paint Brush stroke starts from, rebuilt
  // only when the selection changed elsewhere; a stroke's tiles show live.
  bool quick_mask_{};
  std::shared_ptr<const core::PaintTileMap> quick_mask_tiles_;
  core::PixelMask quick_mask_source_;  // the selection the tiles show
  core::Uuid quick_mask_layer_;
  [[nodiscard]] bool quick_mask_painting() const;
  [[nodiscard]] const core::PaintTileMap& quick_mask_tiles(const core::Uuid& layer);
  // Routes a Paint Layer stroke's tiles: into the document, or into the Quick Mask.
  core::ActionResult stream_stroke_tiles(const core::Uuid& layer, core::PaintTileMap tiles, bool quick_mask);
  core::ActionResult commit_quick_mask(const core::Uuid& layer, core::PaintTileMap tiles);
  bool pixel_selection_pointer(QPointF, Qt::KeyboardModifiers, int phase, Qt::MouseButton = Qt::LeftButton);
  // Smart modes (product_canvas_pixel_selection_smart.cpp).
  bool object_selection_pointer(QPointF, Qt::KeyboardModifiers, int phase);
  bool magnetic_selection_pointer(QPointF, Qt::KeyboardModifiers, int phase);
  void request_object_hover(core::Point layer_point);
  void poll_object_hover();
  void apply_magnetic_wire(std::vector<core::Point> path);
  void close_magnetic_selection();
  bool smart_selection_key(int key);
  [[nodiscard]] application::PixelSelectionJob::Work smart_selection_work() const;
  void append_smart_selection_overlay(renderer::CanvasOverlay&, const core::AffineTransform& mapping) const;
  // The targeted layer's image, kept while its pixels and domain are unchanged.
  struct SmartLayerImage final {
    core::Uuid layer;
    core::PaintTileMap tiles;
    std::shared_ptr<const application::SampledPixels> sample;
    core::PixelRect domain;
    std::shared_ptr<const application::SmartSelectionImage> image;
  };
  std::optional<SmartLayerImage> smart_image_;
  [[nodiscard]] std::shared_ptr<const application::SmartSelectionImage> cached_smart_image(
      const core::PaintLayerIntent&, const std::shared_ptr<const application::SampledPixels>&, core::PixelRect domain) const;
  void keep_smart_image(const core::Uuid& layer, const core::PaintTileMap& tiles,
                        std::shared_ptr<const application::SampledPixels>,
                        std::shared_ptr<const application::SmartSelectionImage>);
  // Object hover: what a click would select, on its own worker so it never
  // delays a gesture. One request runs at a time; the latest point waits.
  application::PixelSelectionJob object_hover_job_;
  struct ObjectHover final {
    core::Uuid layer;
    core::PaintTileMap tiles;
    core::PixelMask mask;
    std::uint64_t generation{};
    core::Point point;  // the prompt that found it
    std::shared_ptr<const application::SampledPixels> sample;
  };
  std::optional<ObjectHover> object_hover_;
  core::Point object_hover_point_;  // what the running hover prompts
  std::optional<core::Point> object_hover_waiting_;
  core::Uuid object_hover_layer_;
  core::PaintTileMap object_hover_tiles_;  // what the running hover read
  std::shared_ptr<const application::SampledPixels> object_hover_sample_;
  // Tablet pressure while the pen touches; Magnetic Lasso narrows its Width.
  std::optional<double> pixel_pen_pressure_;
  // Re-applies a marquee drag when Shift/Alt change without pointer motion.
  bool pixel_marquee_modifier_key(QKeyEvent*, bool pressed);
  void move_pixel_transform(core::Point, Qt::KeyboardModifiers);
  [[nodiscard]] std::array<core::Point, 9> pixel_transform_handles() const;
  void append_pixel_selection_overlay(renderer::CanvasOverlay&) const;
  // Fill tool: one sample of the fill target per session, hover previews on
  // their own worker, and clicks that reuse the previewed region.
  bool fill_tool_active_{};
  FillToolOptions fill_options_;
  struct FillSession final {
    core::Uuid target;
    std::int32_t frame{};
    FillSample sample{};
    core::AffineTransform to_pixel;  // world -> layer pixels
    core::PixelRect domain;
    std::vector<std::uintptr_t> signature;  // what the sample was built from
    std::shared_ptr<const core::PaintFillSample> pixels;
    std::shared_ptr<const core::PaintFillWalls> walls;  // latest, reused for the same seed color
    std::uint64_t id{};
    bool behind_lines{};
    bool quick_mask{};  // fills paint the target's Quick Mask, not its pixels
    QString sources;
  };
  std::optional<FillSession> fill_session_;
  // What a Sample setting reads for a target (Fill and Pixel Select): Reference
  // Layers falls back to Current Layer without Fill References; rendered sources
  // carry a signature of what they draw.
  struct SampleSources final {
    FillSample sample{FillSample::current};
    std::vector<core::Uuid> references;
    std::unordered_set<core::Uuid> kept;  // references and their descendants
    std::vector<std::uintptr_t> signature;
  };
  [[nodiscard]] SampleSources sample_sources(const core::Uuid& target, FillSample) const;
  [[nodiscard]] std::shared_ptr<const core::PaintBackdrop> sample_backdrop(const SampleSources&,
                                                                          const core::AffineTransform& to_pixel) const;
  std::uint64_t fill_session_ids_{};
  struct FillPreview final {
    std::uint64_t session{};
    std::shared_ptr<const core::PaintFillPreview> result;
  };
  std::optional<FillPreview> fill_preview_;
  std::optional<std::pair<int, int>> fill_hover_, fill_requested_;
  application::PixelSelectionJob fill_job_;
  QTimer* fill_timer_{};
  bool fill_overlay_dirty_{};
  void deactivate_fill_tool();
  bool fill_pointer(QPointF, int phase, Qt::MouseButton = Qt::NoButton);
  bool prepare_fill_session();
  [[nodiscard]] bool fill_preview_covers(int x, int y) const;
  void request_fill_preview(int x, int y);
  void tick_fill_tool();
  // One undoable fill gesture: the regions it filled, its lasso (world points)
  // and the line layer Lines mode recolors.
  struct FillGesture final {
    struct Lines final {
      core::Uuid id;
      core::AffineTransform to_pixel;
      core::PixelRect domain;
    };
    std::vector<std::shared_ptr<const core::PaintFillRegion>> regions;
    std::vector<core::Point> lasso;
    std::optional<Lines> lines;
    bool changed{};
  };
  std::optional<FillGesture> fill_gesture_;
  // Vector fills: the hovered Live Fill face, from faces cached per scene.
  struct LivePaintHover final {
    core::Uuid group;
    std::uint64_t generation{};
    core::LivePaintView view;
    std::shared_ptr<const core::PixelSelectionContours> face;
  };
  std::optional<LivePaintHover> live_paint_hover_;
  bool live_paint_pointer(core::Point world, int phase);
  [[nodiscard]] core::PaintPixel fill_color() const;
  bool begin_fill_gesture();
  void finish_fill_gesture(bool accept);
  void apply_fill_at(int x, int y);
  void append_fill_overlay(renderer::CanvasOverlay&) const;
