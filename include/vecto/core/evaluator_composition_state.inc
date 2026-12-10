  // A root owns the bounded lane cache; children borrow it without ownership cycles.
  std::shared_ptr<struct CompositionEvaluationContext> composition_context_owner_;
  std::weak_ptr<struct CompositionEvaluationContext> composition_context_;
  std::optional<Uuid> composition_root_;
  std::optional<Uuid> output_artboard_;
  bool exclude_guides_{};
  std::string composition_lane_;
  unsigned composition_depth_{};
  const Document* composition_authored_{};
  void begin_composition_frame(const Document&);
  std::shared_ptr<RectangleEvaluator> composition_evaluation_lane(const std::string&, double scale);
  std::shared_ptr<const EvaluatedScene> evaluate_composition(const Document&, const GroupIntent&,
      double parent_seconds, double effective_scale, std::optional<EvaluationWarning>&);
