#include "advanced_effect_controls.hpp"
#include "aperture_preset_combo.hpp"
#include "fx_source_picker.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/lens_blur_presets.hpp"
#include "vecto/core/reference_animation.hpp"
#include <QtCore/QThreadPool>
#include <QtCore/QtMath>
#include <QtGui/QImage>
#include <QtWidgets/QApplication>

namespace vecto::ui::windows {
void AdvancedEffectControls::setup_lens_blur(QVBoxLayout* root) {
  lens_controls_ = new QWidget(this);
  auto* layout = new QVBoxLayout(lens_controls_);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(5);
  layout->addWidget(new AttributeGroupTitle(QStringLiteral("Aperture"), lens_controls_));
  if (lens_preview_factory()) {
    lens_preview_ = lens_preview_factory()(lens_controls_);
    layout->addWidget(lens_preview_.widget);
  }
  lens_preset_ = make_aperture_preset_combo(lens_controls_, QStringLiteral("LensBlurPreset"));
  layout->addWidget(lens_preset_);
  connect(lens_preset_, qOverload<int>(&QComboBox::activated), this, [this](int index) {
    if (refreshing_ || index <= 0) return;
    commit_gesture();
    const auto result = editor_.effects.set_lens_blur_preset(selected_(core::EffectType::lens_blur), std::size_t(index - 1));
    if (!result.ok) { failed_(QString::fromStdString(result.message)); return; }
    changed_();
  });
  lens_source_ = make_fx_source_picker(editor_, lens_controls_, "LensBlurSource", "Lens Blur aperture source",
      &core::EffectProperties::lens_source,[this](const core::EffectProperties& patch) {
        apply_once(patch, "Set Lens Blur Aperture");
      });
  lens_source_->setLabels("Lens Blur aperture source", "Circle (no source)",
      "Drop or pick aperture artwork", "Clear source and use a circle");
  lens_source_->setToolTip(QStringLiteral("Live artwork, including its modifiers and effects. Transparent and black areas transmit no light."));
  layout->addWidget(keyed(lens_source_, "lens.source", QStringLiteral("Aperture")));
  bind_default(lens_source_, &core::EffectProperties::lens_source, std::optional<core::Uuid>{});
  lens_edit_ = new QPushButton(QStringLiteral("Edit aperture artwork"), lens_controls_);
  lens_edit_->setObjectName("LensBlurEditSource");
  layout->addWidget(lens_edit_);
  connect(lens_edit_, &QPushButton::clicked, this, [this] {
    commit_gesture();
    if (!effect_ || !effect_->lens_source) return;
    auto source = *effect_->lens_source;
    if (const auto* branch = editor_.session.displayed_document().find_fx_branch_source(source)) source = branch->owner;
    const auto* children = editor_.session.displayed_document().children_of(source);
    if (children && children->size() == 1) source = children->front();
    const auto result = editor_.session.set_selection(source);
    if (!result.ok) { failed_(QString::fromStdString(result.message)); return; }
    changed_();
  });
  const auto number = [&](QVBoxLayout* into, const char* property, const char* label,
      double core::LensBlurSettings::* member, std::optional<double> core::LensBlurPatch::* patch,
      double low, double high, double step) {
    auto* control = settings_number(lens_numbers_, &core::EffectEntry::lens, &core::EffectProperties::lens,
        property, label, member, patch, low, high, step, 1., 2);
    auto* row = keyed(control, property);
    into->addWidget(row);
    return row;
  };
  auto* rotation = number(layout, "lens.rotation", "Rotation", &core::LensBlurSettings::rotation, &core::LensBlurPatch::rotation, -3600, 3600, 1);
  auto* aspect = number(layout, "lens.aspect", "Aspect", &core::LensBlurSettings::aspect, &core::LensBlurPatch::aspect, .05, 20, .01);
  pair_property_rows(layout, rotation, aspect);
  // Low-frequency aperture shaping starts folded.
  auto* detail = new CollapsibleAttributeSection(QStringLiteral("Aperture Detail"), [&](QWidget* parent) {
    auto* body = new QWidget(parent);
    auto* column = new QVBoxLayout(body);
    column->setContentsMargins(0, 0, 0, 0); column->setSpacing(5);
    number(column, "lens.frame_size", "Source frame", &core::LensBlurSettings::frame_size, &core::LensBlurPatch::frame_size, 1, 1000000, 1);
    number(column, "lens.rim", "Rim strength", &core::LensBlurSettings::rim, &core::LensBlurPatch::rim, 0, 8, .01);
    number(column, "lens.rim_width", "Rim width (%)", &core::LensBlurSettings::rim_width, &core::LensBlurPatch::rim_width, .1, 25, .1);
    number(column, "lens.sharpness", "Edge sharpness", &core::LensBlurSettings::sharpness, &core::LensBlurPatch::sharpness, 0, 4, .1);
    return body;
  }, lens_controls_);
  detail->setDefaultExpanded(false);
  layout->addWidget(detail);
  root->addWidget(lens_controls_);
}

void AdvancedEffectControls::refresh_lens_blur() {
  const bool visible = effect_ && effect_->type == core::EffectType::lens_blur;
  lens_controls_->setVisible(visible);
  if (!visible) { if (lens_preview_.update) lens_preview_.update(nullptr); return; }
  lens_preset_->setCurrentIndex(0);
  for (const auto& number : lens_numbers_) show_mixed(*number.control, number.read);
  const auto entries = selected_intents();
  const bool mixed = std::ranges::any_of(entries, [&](const auto* entry) { return entry->lens_source != effect_->lens_source; });
  lens_source_->setReference(effect_->lens_source);
  lens_source_->setMixed(mixed);
  lens_edit_->setEnabled(!mixed && effect_->lens_source.has_value());
  if (!lens_preview_.update) return;
  const auto& scene = editor_.frame.scene();
  const core::EvaluatedEffect* evaluated{};
  const auto find = [&](const auto& styles) {
    for (const auto& style : styles) for (const auto& entry : style.effects)
      if (entry.effect == effect_->id) { evaluated = &entry; return; }
  };
  if (!mixed) {
    for (const auto& item : scene.items) { find(item.style_program.view()); if (evaluated) break; }
    if (!evaluated) for (const auto& scope : scene.paint_scopes) { find(scope.filters); if (evaluated) break; }
  }
  lens_preview_.update(evaluated);
}
} // namespace vecto::ui::windows
