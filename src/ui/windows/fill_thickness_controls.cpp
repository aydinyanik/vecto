#include "fill_thickness_controls.hpp"

#include "vecto/core/editor_services.hpp"
#include "vecto/core/material_animation.hpp"
#include "vecto/core/session_commands.hpp"

namespace vecto::ui::windows {
namespace {

// Range and default of a shared thickness number (thickness_properties.inc).
struct NumberRange final { double low, high, initial; };
NumberRange number_range(std::string_view name) {
#define VECTO_THICKNESS_NUMBER(S, M, LABEL, LOW, HIGH) \
  if (name == "thickness." S) return {LOW, HIGH, core::ThicknessSettings{}.M};
#include "vecto/core/thickness_properties.inc"
#undef VECTO_THICKNESS_NUMBER
  return {0, 1, 0};
}

// A base-value patch of one number in stored units.
core::MaterialProperties number_patch(std::string_view name, double value) {
  core::MaterialProperties patch;
#define VECTO_THICKNESS_NUMBER(S, M, LABEL, LOW, HIGH) \
  if (name == "thickness." S) patch.thickness_##M = value;
#include "vecto/core/thickness_properties.inc"
#undef VECTO_THICKNESS_NUMBER
  return patch;
}

double number_value(const core::ThicknessSettings& settings, std::string_view name) {
#define VECTO_THICKNESS_NUMBER(S, M, LABEL, LOW, HIGH) \
  if (name == "thickness." S) return settings.M;
#include "vecto/core/thickness_properties.inc"
#undef VECTO_THICKNESS_NUMBER
  return 0.0;
}

}  // namespace

FillThicknessControls::FillThicknessControls(Callbacks callbacks, QWidget* parent)
    : QWidget(parent), callbacks_(std::move(callbacks)) {
  setObjectName(QStringLiteral("FillThicknessControls"));
  form_ = new QFormLayout(this);
  form_->setContentsMargins(0, 0, 0, 0);
  source_ = new ObjectReferencePicker({callbacks_.source, callbacks_.object_name, callbacks_.object_at_global}, this);
  source_->setObjectName(QStringLiteral("FillThicknessSource"));
  source_->setAccessibleName(QStringLiteral("Thickness Fill source object"));
  source_->setLabels(QStringLiteral("Source"), QStringLiteral("Self"),
      QStringLiteral("Drop an Object Manager row or pick an object; clear uses the fill's own shape"),
      QStringLiteral("Use the fill's own shape"));
  form_->addRow(QStringLiteral("Source"), source_);
  add_number(QStringLiteral("Min Thickness"), "thickness.min",
      QStringLiteral("Local thickness, in document units, at the start of the ramp"));
  add_number(QStringLiteral("Max Thickness"), "thickness.max",
      QStringLiteral("Local thickness, in document units, at the end of the ramp. Thickness is the diameter "
                     "of the largest circle that fits inside the shape and covers the point."));
}

void FillThicknessControls::add_number(QString label, std::string name, QString tooltip) {
  const auto range = number_range(name);
  auto* field = new ScrubbableDoubleSpinBox(this);
  field->setRange(range.low, range.high);
  field->setDecimals(2);
  field->setSingleStep(1.0);
  field->setScrubStep(1.0);
  field->setDefaultValue(range.initial);
  field->setValue(range.initial);
  field->setToolTip(tooltip);
  field->setObjectName(QStringLiteral("FillThickness") + QString(label).remove(QLatin1Char(' ')));
  field->setAccessibleName(QStringLiteral("Thickness ") + label);
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, name](double value) {
    if (refreshing_ || (callbacks_.begin_gesture && !callbacks_.begin_gesture())) return;
    if (callbacks_.material_changed) callbacks_.material_changed(number_patch(name, value));
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { if (callbacks_.finish_gesture) callbacks_.finish_gesture(); });
  field->setEditingCanceledCallback([this] { if (callbacks_.cancel_gesture) callbacks_.cancel_gesture(); });
  form_->addRow(label, field);
  numbers_.push_back({std::move(name), field});
}

void FillThicknessControls::setMaterial(const core::FillMaterialIntent& material) {
  refreshing_ = true;
  for (const auto& number : numbers_) {
    const QSignalBlocker block(number.field);
    number.field->setValue(number_value(material.thickness, number.name));
  }
  source_->setReference(material.thickness_source);
  refreshing_ = false;
}

void FillThicknessControls::configureAnimation(core::EditorServices& editor, NoiseAnimationAddresses addresses,
    std::function<void()> changed, std::function<void(QString)> failed) {
  const auto binding = [&](const std::string& name) {
    return AuthoredControlBinding{.animatable = true, .addresses = [addresses, name] { return addresses(name); }};
  };
  bindings_.formRow(editor, *form_, source_, binding("thickness.source"), changed, failed);
  for (const auto& number : numbers_) bindings_.formRow(editor, *form_, number.field, binding(number.name), changed, failed);
  refresh_mixed_ = [this, &editor, addresses] {
    const auto& sampled = editor.session.displayed_document();
    for (const auto& number : numbers_) show_component_numeric_mixed(*number.field, sampled, addresses(number.name), 1.0);
    std::optional<core::AnimationValue> first;
    bool mixed{};
    for (const auto& target : addresses("thickness.source"))
      if (const auto value = core::animation_base_value(sampled, target.owner, target.property)) {
        if (first && *first != *value) mixed = true;
        if (!first) first = value;
      }
    source_->setMixed(mixed);
    source_->setClearWhenEmpty(mixed);
    bindings_.refresh();
  };
}

void FillThicknessControls::refreshMixed() {
  if (refresh_mixed_) refresh_mixed_();
}

}  // namespace vecto::ui::windows
