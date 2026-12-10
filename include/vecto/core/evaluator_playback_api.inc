  // Onion skin for document editors (before/after distinct drawings, 0 = off).
  // Onion frames bypass the playback cache; outputs never enable it.
  // Editor onion skin from the drawing session; off when `onion` is false.
  void set_onion(const DrawingSessionSettings& settings);
  // The Drawing Layer whose Tween bar is open: on its in-betweens the scene carries match
  // lines and onion ghosts of both key cels. Empty for none.
  void set_tween_display(const Uuid& layer);
  // Shift-and-trace offsets per ghosted drawing. Republishes the current scene
  // with moved ghosts (one full board redraw) without evaluating anything.
  void set_onion_trace(std::vector<std::pair<Uuid, AffineTransform>> offsets);
  // Enabled only for document editors; exports/probes remain cache-independent.
  void enable_playback_cache();
  void invalidate_playback_cache();
  // Exact pause takes priority over copying a new Preview-quality cache entry.
  void defer_playback_retention() noexcept { playback_defer_next_ = true; }
  [[nodiscard]] PlaybackFrameKey playback_context() const;
  [[nodiscard]] std::shared_ptr<PlaybackSession> playback_session() const { return playback_session_; }
  void cache_playback_range(const Document&, std::int32_t first, std::int32_t last,
                            std::optional<Uuid> active_artboard) const;
  void cancel_playback_caching() const;
  // Display-only output-resolution frames: cache ranges evaluate at this scale, not the canvas zoom.
  void set_playback_range_scale(std::optional<double> scale) noexcept { playback_range_scale_ = scale; }
  // While playing, the playhead advancing through the range does not restart the pass.
  void service_playback_cache(const Document&, std::int32_t first, std::int32_t last,
                             std::optional<Uuid> active_artboard, bool playing = false) const;
  [[nodiscard]] bool set_playback_view(std::string);
  void set_editor_camera(std::shared_ptr<const EditorCameraView>);
  [[nodiscard]] const EditorCameraView* editor_camera() const noexcept { return editor_camera_.get(); }
