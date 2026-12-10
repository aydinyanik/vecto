struct ArtisticTextEvaluation final {
  std::shared_ptr<const EvaluatedTextLayout> layout;
  std::shared_ptr<const CanonicalPath> path;
  std::shared_ptr<const TextPaintPlan> paint_plan;
  double average_baseline{};
  std::optional<std::string> warning{};
};

// Maps shaped text onto one Curve contour. Both paths and layout are disposable;
// TextIntent and its UTF-8/rich spans remain authoritative and untouched.
[[nodiscard]] ArtisticTextEvaluation evaluate_artistic_text(
    const TextIntent& text, const std::shared_ptr<const EvaluatedTextLayout>& layout,
    const std::shared_ptr<const CanonicalPath>& source_path,
    const std::shared_ptr<const TextPaintPlan>& paint_plan,
    EvaluationQuality quality);

