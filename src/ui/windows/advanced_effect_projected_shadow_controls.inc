// All fields share FX transactions, mixed editing and typed animation bindings.
struct ProjectedNumber {
  vecto::ui::ScrubbableDoubleSpinBox* control;
  QWidget* row;
  double core::EffectEntry::* intent;
  std::optional<double> core::EffectProperties::* edit;
  double scale;
};
struct ProjectedToggle { MixedStateCheckBox* control; bool core::EffectEntry::* intent; };
QWidget* projected_shadow_{};
QComboBox* projected_edge_{};
QWidget* projected_edge_row_{};
std::vector<ProjectedNumber> projected_numbers_;
std::vector<ProjectedToggle> projected_toggles_;

void setup_projected_shadow(QVBoxLayout* root);

void refresh_projected_shadow();
