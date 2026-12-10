// Included inside AdvancedEffectControls; the shared mode edits every selected
// blur, even when the selection contains different blur types.
QComboBox* blur_color_{};
QWidget* blur_color_row_{};
MixedStateCheckBox* blur_protect_alpha_{};
QWidget* blur_protect_alpha_row_{};
vecto::ui::ScrubbableDoubleSpinBox* radial_center_x_{};
vecto::ui::ScrubbableDoubleSpinBox* radial_center_y_{};
MixedStateCheckBox* radial_sharp_{};

std::vector<core::EffectSelection> blur_color_targets() const;

// Every selected blur, Lens Blur included (Protect Alpha applies to the whole Blur category).
std::vector<core::EffectSelection> blur_protect_alpha_targets() const;

void setup_blur_color(QVBoxLayout* root);

void refresh_blur_color();

void setup_radial_blur(QVBoxLayout* root);

void refresh_radial_blur_mixed();
