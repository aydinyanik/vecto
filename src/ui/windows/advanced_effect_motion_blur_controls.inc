// Included in AdvancedEffectControls; shared numeric transactions and animation.
void setup_motion_blur(QVBoxLayout* root);

void refresh_motion_blur();

QWidget* motion_blur_{};
QComboBox* motion_blur_mode_{};
QComboBox* motion_blur_rendering_{};
MixedStateCheckBox* motion_blur_override_{};
vecto::ui::ScrubbableDoubleSpinBox *motion_blur_shutter_{}, *motion_blur_samples_{}, *motion_blur_alignment_{};
