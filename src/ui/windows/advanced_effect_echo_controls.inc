// Included inside AdvancedEffectControls.
  void setup_echo(QVBoxLayout* root);

  bool echo_curve_gesture() const;

  std::vector<core::AnimationPropertyAddress> echo_point_addresses(
      const std::vector<core::EffectSelection>& targets,const core::Uuid& source,
      std::size_t channel,SplineProfileEditor* curve) const;

  void refresh_echo_curve(SplineProfileEditor* curve,std::size_t channel);

  void refresh_echo();

  void clear_echo_curves();

  QWidget *echo_{}, *echo_time_{}, *echo_distance_{};
  QComboBox *echo_mode_{}, *echo_content_{};
  MixedStateCheckBox* echo_on_top_{};
  vecto::ui::ScrubbableDoubleSpinBox *echo_interval_{}, *echo_copies_{},
      *echo_spacing_{}, *echo_max_distance_{};
  QTabWidget* echo_curves_{};
  std::array<SplineProfileEditor*, 3> echo_editors_{};
  InspectorRefresh echo_refresh_;
