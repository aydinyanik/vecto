// Included inside AdvancedEffectControls. Numeric companions reuse the spline
// command path and the existing effect-gesture/animation bindings.
  std::optional<std::size_t> selected_curve_point_index() const;

  std::vector<core::AnimationPropertyAddress> curve_coordinate_addresses(bool input) const;

  void refresh_curve_point_fields();

  void edit_curve_coordinate(bool input, double value);

  void setup_curve_point_fields();
