// Included inside AdvancedEffectControls.
  void connect_numeric();

  std::vector<const core::EffectEntry*> selected_intents() const;

  template <typename Getter>
  void show_mixed(vecto::ui::ScrubbableDoubleSpinBox& field,
                  Getter getter, double scale = 1.0) {
    const auto entries = selected_intents();
    if (entries.empty()) return;
    const double first = getter(*entries.front()) * scale;
    const bool mixed = std::ranges::any_of(entries, [&](const auto* entry) {
      return getter(*entry) * scale != first;
    });
    set_numeric_mixed(field, mixed, first);
  }

  template <typename Getter>
  void show_mixed(MixedStateCheckBox& field, Getter getter) {
    const auto entries = selected_intents();
    if (entries.empty()) return;
    const bool first = getter(*entries.front());
    const bool mixed = std::ranges::any_of(entries, [&](const auto* entry) {
      return getter(*entry) != first;
    });
    const QSignalBlocker blocker(&field);
    field.setCheckState(mixed ? Qt::PartiallyChecked
                              : first ? Qt::Checked : Qt::Unchecked);
  }
