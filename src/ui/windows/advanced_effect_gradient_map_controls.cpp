#include "advanced_effect_controls.hpp"

namespace vecto::ui::windows {

void AdvancedEffectControls::setup_gradient_map(QVBoxLayout* root) {
  gradient_map_ = new QWidget(this);
  gradient_map_->setObjectName(QStringLiteral("GradientMapEffectControls"));
  auto* layout = new QGridLayout(gradient_map_);
  layout->setContentsMargins(0, 0, 0, 0); layout->setHorizontalSpacing(8); layout->setVerticalSpacing(5);
  layout->setColumnStretch(1, 1);
  const auto mode = [this, layout]<class T, std::size_t N>(int row, const char* name, const char* label,
      T core::GradientMapSettings::* member, std::optional<T> core::GradientMapPatch::* patch,
      const std::array<std::string_view, N>& labels) {
    const std::string property = std::string("gradient_map.") + name;
    auto* combo = new QComboBox(gradient_map_);
    combo->setObjectName(QString::fromStdString(property));
    combo->setAccessibleName(QString::fromLatin1(label));
    combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    for (std::size_t i = 0; i < labels.size(); ++i)
      combo->addItem(QString::fromUtf8(labels[i].data(), qsizetype(labels[i].size())), int(i));
    auto submit = [this, patch](T value) {
      core::EffectProperties edit; edit.gradient_map.emplace().*patch = value;
      const QPointer<AdvancedEffectControls> alive(this);
      apply_once(edit, "Set Gradient Map");
      if (alive) refresh_gradient_map();
    };
    bind_property_default(combo, core::GradientMapSettings{}.*member, submit);
    connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this, combo, submit](int index) {
      if (!refreshing_ && index >= 0) submit(static_cast<T>(combo->itemData(index).toInt()));
    });
    gradient_map_enum_refresh_.push_back([this, combo, member] {
      const auto entries = selected_intents();
      const auto value = entries.empty() ? effect_->gradient_map.*member : entries.front()->gradient_map.*member;
      const bool mixed = std::ranges::any_of(entries, [&](const auto* e) { return e->gradient_map.*member != value; });
      set_combo_mixed(*combo, mixed, combo->findData(int(value)));
    });
    layout->addWidget(new QLabel(QString::fromLatin1(label), gradient_map_), row, 0);
    layout->addWidget(keyed(combo, property), row, 1);
  };
  mode(0, "source", "Source", &core::GradientMapSettings::source,
       &core::GradientMapPatch::source, core::kGradientMapSourceLabels);
  // Source Position: the ramp lookup is this value, so a Field can drive every pixel's color.
  auto* position = settings_number(gradient_map_numbers_, &core::EffectEntry::gradient_map,
      &core::EffectProperties::gradient_map, "gradient_map.position", "Position",
      &core::GradientMapSettings::position, &core::GradientMapPatch::position, 0, 1, 1, 100, 1);
  position->setSuffix(QStringLiteral("%"));
  gradient_map_position_ = keyed(position, "gradient_map.position");
  layout->addWidget(gradient_map_position_, 1, 0, 1, 2);
  auto* strength = settings_number(gradient_map_numbers_, &core::EffectEntry::gradient_map,
      &core::EffectProperties::gradient_map, "gradient_map.strength", "Strength",
      &core::GradientMapSettings::strength, &core::GradientMapPatch::strength, 0, 1, 1, 100, 1);
  strength->setSuffix(QStringLiteral("%"));
  layout->addWidget(keyed(strength, "gradient_map.strength"), 2, 0, 1, 2);
  // Mapping is the shared page title; the ramp editor follows this Gradient group.
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Gradient"), gradient_map_), 3, 0, 1, 2);
  mode(4, "color_space", "Color Space", &core::GradientMapSettings::color_space,
       &core::GradientMapPatch::color_space, core::kBlendColorSpaceLabels);
  root->addWidget(gradient_map_);
}

void AdvancedEffectControls::refresh_gradient_map() {
  const bool visible = effect_ && effect_->type == core::EffectType::gradient_map;
  gradient_map_->setVisible(visible);
  if (!visible) return;
  const bool was_refreshing = refreshing_; refreshing_ = true;
  for (const auto& refresh : gradient_map_enum_refresh_) refresh();
  for (const auto& value : gradient_map_numbers_) show_mixed(*value.control, value.read);
  const auto entries = selected_intents();
  gradient_map_position_->setVisible(entries.empty()
      ? effect_->gradient_map.source == core::GradientMapSource::position
      : std::ranges::any_of(entries, [](const auto* entry) { return entry->gradient_map.source == core::GradientMapSource::position; }));
  refreshing_ = was_refreshing;
}

} // namespace vecto::ui::windows
