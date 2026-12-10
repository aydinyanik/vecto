// Included inside AdvancedEffectControls.
  static QColor curve_channel_color(std::size_t channel);

  void setup_curve_channels();

  void refresh_curve_presentation(std::size_t channel);

  static bool same_curve_shape(const std::vector<core::SplineProfilePoint>& a,
                               const std::vector<core::SplineProfilePoint>& b);

  void sync_local(const std::vector<core::EffectSelection>& targets);

  void refresh_after_edit();

  void clear_curve_editor();

  void rebuild_curve_editor(bool same_effect = true);

  void refresh_curve_editor_state(std::size_t channel, const std::vector<core::EffectSelection>& targets);

  InspectorRefresh curve_refresh_;
