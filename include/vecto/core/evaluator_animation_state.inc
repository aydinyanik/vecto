// Authored revision and disposable sampled state for timeline evaluation.
  std::uint64_t animation_source_revision_{};
  double trim_frame_{};
  struct OnionRequest final {
    OnionQuery query{0, 0};
    double before_opacity{}, after_opacity{};
    Color before_tint{}, after_tint{};
    std::vector<Uuid> pinned;
    double pinned_opacity{};
    Color pinned_tint{};
    Uuid tween_layer;  // set_tween_display
    bool operator==(const OnionRequest&) const = default;
  } onion_;
  std::vector<std::pair<Uuid, AffineTransform>> onion_trace_;
  std::optional<Document> animation_document_;
  // While a timeline frame evaluates: its authored source and the owners carrying
  // graph, pose or physics values, so particle histories reuse authored inputs.
  const Document* particle_history_document_{};
  std::vector<Uuid> particle_derived_owners_;
  // The previous frame's overlays of sampled track and graph-written values.
  SampledValues animation_samples_;
  SampledValues graph_samples_;
  SampledValues pose_samples_;  // Poses tag writes (rig_pose_layer.hpp)
  // FX Graph values per object (fx_graph.hpp), "object:property" -> value.
  std::unordered_map<std::string, AnimationValue> fx_graph_values_;
  GraphEvaluationCache graph_cache_;
  GraphEvaluation graph_evaluation_;
  std::unordered_set<std::string> graph_geometry_changed_;
  std::shared_ptr<PlaybackSession> playback_session_;
  std::unordered_map<std::shared_ptr<VideoFrameSource>, std::shared_ptr<VideoFrameReader>> playback_video_readers_;
  PlaybackFrameKey playback_frame_;
  std::shared_ptr<const PlaybackTimeMap> playback_time_map_;
  std::string playback_time_map_context_;
  // The hold spans last built, and the track and group storage they were built from. A
  // rendered edit that writes neither keeps the spans (playback_time_map.inc).
  std::shared_ptr<const PlaybackTimeMap> playback_hold_map_;
  std::shared_ptr<const std::vector<AnimationTrack>> playback_hold_tracks_;
  detail::IndexedStore<GroupIntent, detail::IndexedKind::group> playback_hold_groups_;
  // Active frames of each clip a frozen Temporal Shift holds, as the spans last saw them.
  std::vector<PlaybackFrameSpan> playback_hold_clips_;
  PlaybackValue playback_hit_;
  bool playback_defer_next_{}, playback_skip_retention_{};
  std::optional<double> playback_range_scale_;
  std::uint64_t playback_source_revision_{}, playback_render_revision_{}, playback_font_generation_{};
  // Advances on every history restore: revision numbers of different branches can repeat.
  std::uint64_t playback_restore_epoch_{};
  // Cached scenes from an earlier revision whose handles and labels refresh_playback_handles
  // found current at this revision and epoch: restoring them again skips the check.
  std::uint64_t playback_handles_revision_{}, playback_handles_epoch_{};
  std::unordered_map<const void*, std::weak_ptr<const void>> playback_handles_current_;
  // The authored document of the cached frames and its restore epoch: a later track-only edit
  // compares its samples with this one's (playback_frame_retention.cpp).
  std::shared_ptr<const Document> playback_document_;
  std::uint64_t playback_document_epoch_{};
  std::string playback_document_id_;
  struct PlaybackLookAhead {
    std::string identity;
    std::uint64_t publication{};
    std::int32_t first{}, last{};
    std::int64_t next{}, remaining{};
    double anchor{};
    int passes{}; bool requested{}; // re-verification passes after a pass that filled gaps
    std::uint64_t backing{}, ram_room{}, gpu_room{}; // backing and free capacity before the last attempt
    std::int64_t resumed_ms{};      // steady clock of the last budget-limited resume
  };
  mutable PlaybackLookAhead playback_look_ahead_;
  void prepare_playback(const Document&, double, std::optional<Uuid>);
  [[nodiscard]] std::shared_ptr<const PlaybackTimeMap> playback_time_map(const Document&);
  // A track-only edit keeps the cached frames of `evaluation` whose samples it left unchanged,
  // installing the edit's hold spans from `map`; false when every frame must go. `map` is
  // asked only when frames are kept: building it walks the document.
  [[nodiscard]] bool retain_unchanged_playback(
      const Document&, const std::string& evaluation,
      const std::function<std::shared_ptr<const PlaybackTimeMap>()>& map);
  [[nodiscard]] bool restore_playback(const Document& authored);
  // Whether a cached interaction-only (FX-stripped) scene may stand in for this evaluation.
  [[nodiscard]] bool interaction_scene_allowed() const noexcept;
  void retain_playback(const EvaluationResult&);
