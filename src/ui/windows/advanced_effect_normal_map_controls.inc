QWidget* normal_map_{};
MixedStateCheckBox* normal_map_normalize_{};
std::vector<EffectNumber> normal_map_numbers_;
std::vector<std::function<void()>> normal_map_enum_refresh_;

template<class T>
QWidget* normal_map_enum(const char* name, const char* label,
    T core::NormalMapSettings::* member, std::optional<T> core::NormalMapPatch::* patch,
    const QStringList& labels) {
  const std::string property = std::string("normal_map.") + name;
  auto* combo = new QComboBox(normal_map_);
  combo->setObjectName(QString::fromStdString(property));
  combo->setAccessibleName(QString::fromLatin1(label));
  combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  combo->addItems(labels);
  const auto submit = [this, patch](T value) {
    core::EffectProperties edit; edit.normal_map.emplace().*patch = value;
    const QPointer<AdvancedEffectControls> alive(this);
    apply_once(edit, "Set Normal Map");
    if (alive) refresh_normal_map();
  };
  bind_property_default(combo, core::NormalMapSettings{}.*member, submit);
  connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, submit](int index) {
    if (!refreshing_ && index >= 0) submit(static_cast<T>(index));
  });
  normal_map_enum_refresh_.push_back([this, combo, member] {
    const auto entries = selected_intents();
    const auto value = entries.empty() ? effect_->normal_map.*member : entries.front()->normal_map.*member;
    const bool mixed = std::ranges::any_of(entries, [&](const auto* e) { return e->normal_map.*member != value; });
    set_combo_mixed(*combo, mixed, int(value));
  });
  return keyed(combo, property, QString::fromLatin1(label));
}

void setup_normal_map(QVBoxLayout* root);
void refresh_normal_map();
