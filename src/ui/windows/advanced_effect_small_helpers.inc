vecto::ui::ScrubbableDoubleSpinBox* field(const char* label, const char* name,
    double minimum, double maximum, double default_value, double step, int decimals = 2);

// Retained numeric FX field: `read` yields the displayed (scaled) value for
// mixed refresh; `write` turns a displayed value into its effect patch.
struct EffectNumber final {
  vecto::ui::ScrubbableDoubleSpinBox* control;
  std::function<double(const core::EffectEntry&)> read;
  std::function<void(core::EffectProperties&, double)> write;
};

// Shared factory for a grouped effect setting (entry.*group).*member, shown at
// `scale` and patched through (properties.*patch_group)->*patch. The step is in
// displayed units (e.g. 1 percentage point), like the shared numeric factory.
template <class Settings, class Patch, class T>
vecto::ui::ScrubbableDoubleSpinBox* settings_number(std::vector<EffectNumber>& numbers,
    Settings core::EffectEntry::* group, std::optional<Patch> core::EffectProperties::* patch_group,
    const std::string& property, const char* label, T Settings::* member,
    std::optional<T> Patch::* patch, double low, double high, double step, double scale,
    int decimals) {
  auto* control = field(label, property.c_str(), low * scale, high * scale,
      (Settings{}.*member) * scale, step, decimals);
  numbers.push_back({control,
      [group, member, scale](const core::EffectEntry& e) { return ((e.*group).*member) * scale; },
      [patch_group, patch, scale](core::EffectProperties& p, double value) {
        (p.*patch_group).emplace().*patch = static_cast<T>(value / scale);
      }});
  return control;
}

QComboBox* channel_combo(const char* name, QWidget* parent);

void update_colorize_visibility(bool colorize, bool mixed = false);

template <typename T>
void bind_default(QWidget* field, std::optional<T> core::EffectProperties::* member, T value) {
  bind_default_value(field, member, [value](const core::EffectEntry&) { return value; });
}

template <typename T, typename Default>
void bind_default_value(QWidget* field, std::optional<T> core::EffectProperties::* member,
                        Default default_value) {
  bind_property_reset(field, [this, member, default_value] {
    if (!effect_) return;
    if (editor_.session.transaction_active()) {
      failed_(QStringLiteral("Finish the active edit before resetting this field"));
      return;
    }
    core::EffectProperties properties;
    (properties.*member).emplace(default_value(*effect_));
    const QPointer<AdvancedEffectControls> alive(this);
    apply_once(properties, "Reset Effect Attribute");
    if (!alive) return;
    const auto refreshed = effect_;
    if (refreshed) setEffect(&*refreshed);
  });
}
