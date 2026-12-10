  struct ColorComponentEdit final {
    core::ColorAnimationComponent component;
    double value;
    std::vector<core::ColorComponentHueHint> powerless_hues;
  };
  using ColorEdit = std::variant<core::Color,ColorComponentEdit,double>;

  // Deferred colors are edit intent, not replacements of the first owner's RGB.
  // Replay uses the same Editor routing as live edits, including scalar Auto Key.
  std::optional<std::pair<core::Color,double>> stagedColor(const core::AnimationPropertyAddress& address) const;
  std::optional<core::Color> colorValue(const core::AnimationPropertyAddress& address) const;
  void updateStagedColor();
  void appendColorEdit(ColorEdit edit);
  core::ActionResult editColorComponent(const std::vector<core::AnimationPropertyAddress>& selected,
      core::ColorAnimationComponent component,double value,std::span<const core::ColorComponentHueHint> powerless_hues);
  void beginColorExposure();
  bool previewColorExposure(double stops);
  core::ActionResult applyColorEdits(const std::vector<core::AppearanceEntrySelection>& selected);
