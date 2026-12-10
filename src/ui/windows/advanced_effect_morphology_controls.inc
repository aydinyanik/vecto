// Retained controls reuse the shared FX gestures, Fields, defaults and animation.
QWidget* morphology_controls_{};
vecto::ui::ScrubbableDoubleSpinBox* morphology_distance_{};
vecto::ui::ScrubbableDoubleSpinBox* morphology_angle_{};
vecto::ui::ScrubbableDoubleSpinBox* morphology_aspect_{};
vecto::ui::ScrubbableDoubleSpinBox* morphology_brightness_{};
vecto::ui::ScrubbableDoubleSpinBox* morphology_threshold_{};
vecto::ui::ScrubbableDoubleSpinBox* morphology_knee_{};
vecto::ui::ScrubbableDoubleSpinBox* morphology_falloff_{};
vecto::ui::ScrubbableDoubleSpinBox* morphology_fringe_{};
SplineProfileEditor* morphology_profile_{};
MixedStateCheckBox* morphology_alpha_{};
QComboBox* morphology_quality_{};
QComboBox* morphology_neighborhood_{};

void setup_morphology(QVBoxLayout* root);

void refresh_morphology();
void refresh_morphology_profile();
[[nodiscard]] std::vector<core::AnimationPropertyAddress> morphology_profile_addresses() const;
