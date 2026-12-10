// Retained controls use the shared component animation, Fields and scrub paths.
QWidget* fragment_shift_{};
QComboBox* fragment_shift_mode_{};
MixedStateCheckBox* fragment_shift_directional_{};
std::vector<EffectNumber> fragment_shift_numbers_;

template<class T>
QWidget* fragment_shift_number(const char* name, const char* label,
    T core::FragmentShiftSettings::* member, std::optional<T> core::FragmentShiftPatch::* patch,
    double low, double high, double step, double scale, int decimals, const char* help) {
  const std::string property = std::string("fragment_shift.") + name;
  auto* control = settings_number(fragment_shift_numbers_, &core::EffectEntry::fragment_shift,
      &core::EffectProperties::fragment_shift, property, label, member, patch, low, high, step, scale, decimals);
  if (scale == 100) control->setSuffix(QStringLiteral("%"));
  control->setToolTip(QString::fromUtf8(help));
  return keyed(control, property);
}

void setup_fragment_shift(QVBoxLayout* root);

void refresh_fragment_shift();
