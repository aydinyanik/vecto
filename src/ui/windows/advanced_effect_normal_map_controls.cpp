#include "advanced_effect_controls.hpp"

namespace vecto::ui::windows {
void AdvancedEffectControls::setup_normal_map(QVBoxLayout* root) {
  normal_map_ = new QWidget(this);
  normal_map_->setObjectName(QStringLiteral("NormalMapEffectControls"));
  auto* layout = new QGridLayout(normal_map_);
  layout->setContentsMargins(0, 0, 0, 0); layout->setHorizontalSpacing(8); layout->setVerticalSpacing(5);
  layout->setColumnStretch(0, 1); layout->setColumnStretch(1, 1);
  auto* source = normal_map_enum("source", "Source Channel", &core::NormalMapSettings::source,
      &core::NormalMapPatch::source, {"Luma", "Alpha", "Red", "Green", "Blue", "Hue", "Saturation", "Lightness", "Value"});
  source->setToolTip(QStringLiteral("Treat the selected input channel as height: brighter is higher. "
      "Luma uses linear Rec.709 luminance; RGB uses straight linear color. "
      "Hue, Saturation (HSV), Lightness (HSL) and Value (HSV) use encoded sRGB."));
  layout->addWidget(source, 0, 0, 1, 2);
  auto* convention = normal_map_enum("convention", "Normal Type", &core::NormalMapSettings::convention,
      &core::NormalMapPatch::convention, {"OpenGL (+Y)", "DirectX (-Y)"});
  convention->setToolTip(QStringLiteral("OpenGL uses +Y up; DirectX reverses the green/Y component. Red/X and Blue/Z are identical."));
  layout->addWidget(convention, 1, 0, 1, 2);
  auto* strength = settings_number(normal_map_numbers_, &core::EffectEntry::normal_map,
      &core::EffectProperties::normal_map, "normal_map.strength", "Strength", &core::NormalMapSettings::strength,
      &core::NormalMapPatch::strength, 0, 100, .1, 1, 2);
  strength->setToolTip(QStringLiteral("Height-to-slope strength. Zero produces flat normals (128, 128, 255)."));
  layout->addWidget(keyed(strength, "normal_map.strength"), 2, 0);
  auto* radius = settings_number(normal_map_numbers_, &core::EffectEntry::normal_map,
      &core::EffectProperties::normal_map, "normal_map.radius", "Radius", &core::NormalMapSettings::radius,
      &core::NormalMapPatch::radius, .1, 100, .1, 1, 2);
  radius->setToolTip(QStringLiteral("Height smoothing radius in owner-local units. Larger values produce broader, smoother normal transitions."));
  layout->addWidget(keyed(radius, "normal_map.radius"), 2, 1);
  normal_map_normalize_ = new MixedStateCheckBox(QStringLiteral("Normalize"), normal_map_);
  normal_map_normalize_->setObjectName(QStringLiteral("normal_map.normalize"));
  normal_map_normalize_->setAccessibleName(QStringLiteral("Normalize"));
  normal_map_normalize_->setToolTip(QStringLiteral(
      "Normalize output normals to unit length. Turn off to encode raw slopes with Z = 1, clamped to the RGB range."));
  const auto normalize = [this](bool value) {
    core::EffectProperties edit; edit.normal_map.emplace().normalize = value;
    const QPointer<AdvancedEffectControls> alive(this);
    apply_once(edit, "Set Normal Map Normalize"); if (alive) refresh_normal_map();
  };
  bind_property_default(normal_map_normalize_, core::NormalMapSettings{}.normalize, normalize);
  connect(normal_map_normalize_, &QCheckBox::clicked, this, [this, normalize](bool value) { if (!refreshing_) normalize(value); });
  layout->addWidget(keyed(normal_map_normalize_, "normal_map.normalize"), 3, 0, 1, 2);
  root->addWidget(normal_map_);
}

void AdvancedEffectControls::refresh_normal_map() {
  const bool visible = effect_ && effect_->type == core::EffectType::normal_map;
  normal_map_->setVisible(visible); if (!visible) return;
  for (const auto& refresh : normal_map_enum_refresh_) refresh();
  for (const auto& number : normal_map_numbers_) show_mixed(*number.control, number.read);
  show_mixed(*normal_map_normalize_, [](const auto& e) { return e.normal_map.normalize; });
  refresh_animation_keys();
}
} // namespace vecto::ui::windows
