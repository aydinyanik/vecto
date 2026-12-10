void setup_chromatic_controls(QVBoxLayout* root);

void refresh_chromatic_controls();

QComboBox* chromatic_channels_{};
MixedStateCheckBox* chromatic_background_aware_{};
QLabel* chromatic_base_label_{};
std::array<QLabel*, 2> chromatic_blend_labels_{};
std::array<BlendModeButton*, 2> chromatic_blends_{};
