  struct WorkspacePreview {
    std::shared_ptr<const EvaluatedScene> scene;
    std::unordered_set<Uuid> dependencies;
    double frame{};
    bool pending{};
  };
  bool workspace_playback_{}, workspace_evaluating_{}, workspace_borrowed_{};
  std::optional<Uuid> workspace_artboard_;
  std::shared_ptr<const EvaluatedScene> workspace_scene_;
  std::unordered_map<Uuid, WorkspacePreview> workspace_previews_;
  std::string workspace_document_;
  std::uint64_t workspace_revision_{}, workspace_structure_{}, workspace_fonts_{}, workspace_generation_{};
  // Publication generations of the workspace scene. A restored playback scene keeps the
  // generation of the evaluator that cached it, which can repeat; renderers compare
  // consecutive generations, so every changed source publishes the next one.
  std::uint64_t workspace_published_generation_{};
  std::pair<std::uint64_t, const void*> workspace_published_source_{};
  EvaluationQuality workspace_quality_{EvaluationQuality::preview};
  std::optional<Uuid> frame_scope_root_;
  std::string frame_scope_document_;
  std::uint64_t frame_scope_revision_{};
  std::unordered_set<Uuid> frame_scope_boards_;
  mutable std::unordered_map<Uuid, bool> frame_scope_owners_;
  void prepare_frame_scope(const Document&);
  bool frame_owner_in_scope(const Document&, const Uuid&) const;
  EvaluationResult evaluate_workspace_frame(const Document&, double, std::optional<Uuid>);
  void copy_workspace_stills_to(RectangleEvaluator&) const;
