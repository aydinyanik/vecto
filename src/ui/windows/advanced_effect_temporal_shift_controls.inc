// Uses the shared scalar gesture, Field attachment and authored animation paths.
QWidget* temporal_shift_{};
vecto::ui::ScrubbableDoubleSpinBox* temporal_offset_{};
QComboBox* temporal_boundary_{};
QComboBox* temporal_units_{};
MixedStateCheckBox* temporal_crossfade_{};
MixedStateCheckBox* temporal_freeze_{};
vecto::ui::ScrubbableDoubleSpinBox* temporal_freeze_at_{};

void setup_temporal_shift(QVBoxLayout* root);

void refresh_temporal_shift();
