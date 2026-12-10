// Included inside GenerateControls. Color transactions retain their source
// widget until the shared picker/sampler has finished dispatching its callback.
  struct ColorFieldState final {
    QPointer<CompactAppearanceColorControl> field;
    core::Color before;
    bool mixed{}, before_mixed{};
  };

  void refresh_color(ColorFieldState& state, const core::PropertyDescriptor& descriptor);

  void finish_color_edit(const std::shared_ptr<ColorFieldState>& state, bool commit);

  static void restore_color(ColorFieldState& state);

  void preview_color(const std::shared_ptr<ColorFieldState>& state,
                     const std::string& id, core::Color color, bool sampled);

  void add_color(const core::PropertyDescriptor& descriptor);
