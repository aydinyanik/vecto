// Common opacity and the existing retained Field-layer editor for spatial FX.
vecto::ui::ScrubbableDoubleSpinBox* effect_opacity_{};
AssignmentControls* effect_fields_{};
QWidget* common_controls_{};
void setup_effect_fields(QVBoxLayout* root);
void refresh_effect_fields();
