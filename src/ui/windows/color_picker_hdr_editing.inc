  // All bounded graphical models edit one normalized color in the document
  // editing profile. Their linear offset/span stay fixed until direct RGB,
  // exposure or replacement edits; OKLCH remains absolute.
  core::ColorSpace graphical_linear_space() const noexcept;

  void rebase_graphical_color(bool retain_coordinates = false);

  void update_graphical_channels();

  void apply_alpha(double alpha);

  void apply_component(core::ColorAnimationComponent component, double value);

  void apply_rgb_component(std::size_t channel, double value);

  void apply_channels();

  void apply_lab_channels();

  void preview_exposure(double stops);

  void finish_exposure();
