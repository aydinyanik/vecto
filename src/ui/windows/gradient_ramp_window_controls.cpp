#include "gradient_ramp_window_controls.hpp"

#include "gradient_ramp_control.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/material_animation.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QSignalBlocker>

namespace vecto::ui::windows {
namespace {

// A base-value patch of one window number in stored units (fractions).
core::MaterialProperties number_patch(std::string_view name, double value) {
  core::MaterialProperties patch;
  if (name == "ramp_offset") patch.ramp_offset = value;
  else if (name == "ramp_scale") patch.ramp_scale = value;
  else patch.ramp_pivot = value;
  return patch;
}

double number_value(const core::GradientRampWindow& window, std::string_view name) {
  return name == "ramp_offset" ? window.offset : name == "ramp_scale" ? window.scale : window.pivot;
}

}  // namespace

GradientRampWindowControls::GradientRampWindowControls(Callbacks callbacks, const QString& prefix, QWidget* parent)
    : QWidget(parent), callbacks_(std::move(callbacks)) {
  setObjectName(prefix + QStringLiteral("RampWindow"));
  row_ = new QHBoxLayout(this);
  row_->setContentsMargins(0, 0, 0, 0);
  row_->setSpacing(6);
  add_number(prefix, QStringLiteral("Offset"), "ramp_offset", -100000000.0, 100000000.0, 0.0,
      QStringLiteral("Moves the gradient colors along the ramp; they wrap around, and 100% is one ramp length"));
  add_number(prefix, QStringLiteral("Scale"), "ramp_scale", 0.1, 100000.0, 100.0,
      QStringLiteral("Stretches or squeezes the ramp about Pivot; Spread fills outside a squeezed ramp"));
  add_number(prefix, QStringLiteral("Pivot"), "ramp_pivot", -100000000.0, 100000000.0, 0.0,
      QStringLiteral("Point along the gradient that stays fixed while Scale changes: 0% start, 100% end"));
  spacing_ = gradient_index_spacing_button(this);
  spacing_->setObjectName(prefix + QStringLiteral("IndexSpacing"));
  connect(spacing_, &QToolButton::clicked, this, [this](bool loop) {
    if (refreshing_ || !callbacks_.changed) return;
    callbacks_.changed({.index_spacing = loop ? core::IndexGradientSpacing::loop : core::IndexGradientSpacing::ends});
  });
}

void GradientRampWindowControls::add_number(const QString& prefix, const QString& label, std::string name,
    double low, double high, double initial, const QString& tooltip) {
  auto* field = new ScrubbableDoubleSpinBox(this);
  field->setRange(low, high);
  field->setDecimals(1);
  field->setSuffix(QStringLiteral("%"));
  field->setSingleStep(1.0);
  field->setScrubStep(1.0);
  field->setDefaultValue(initial);
  field->setValue(initial);
  field->setToolTip(tooltip);
  field->setFieldLabel(label);
  field->setObjectName(prefix + QStringLiteral("Ramp") + label);
  field->setAccessibleName(QStringLiteral("Gradient ramp ") + label.toLower());
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, name](double value) {
    if (refreshing_ || (callbacks_.begin_gesture && !callbacks_.begin_gesture())) return;
    if (callbacks_.changed) callbacks_.changed(number_patch(name, value / 100.0));
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { if (callbacks_.finish_gesture) callbacks_.finish_gesture(); });
  field->setEditingCanceledCallback([this] { if (callbacks_.cancel_gesture) callbacks_.cancel_gesture(); });
  row_->addWidget(field, 1);
  numbers_.push_back({std::move(name), field});
}

void GradientRampWindowControls::setWindow(const core::GradientRampWindow& window, core::IndexGradientSpacing spacing) {
  refreshing_ = true;
  for (const auto& number : numbers_) {
    const QSignalBlocker block(number.field);
    number.field->setValue(number_value(window, number.name) * 100.0);
  }
  show_gradient_index_spacing(spacing_, spacing == core::IndexGradientSpacing::loop);
  refreshing_ = false;
}

void GradientRampWindowControls::setControlsEnabled(bool enabled) {
  for (const auto& number : numbers_) number.field->setEnabled(enabled);
  spacing_->setEnabled(enabled);
}

void GradientRampWindowControls::configureAnimation(core::EditorServices& editor, NoiseAnimationAddresses addresses,
    std::function<void()> changed, std::function<void(QString)> failed) {
  const auto binding = [&](const std::string& name) {
    return AuthoredControlBinding{.animatable = true, .addresses = [addresses, name] { return addresses(name); }};
  };
  // Each field keeps its slot on the shared row; the binding wraps it in place.
  for (const auto& number : numbers_) {
    const int index = row_->indexOf(number.field);
    row_->removeWidget(number.field);
    row_->insertWidget(index, bindings_.row(editor, number.field, binding(number.name), changed, failed, this).widget, 1);
  }
  if (auto* key = bindings_.leading(editor, spacing_, binding("index_spacing"), changed, failed, this)) key->hide();
  refresh_mixed_ = [this, &editor, addresses] {
    const auto& sampled = editor.session.displayed_document();
    for (const auto& number : numbers_) show_component_numeric_mixed(*number.field, sampled, addresses(number.name), 100.0);
    std::optional<core::AnimationValue> first;
    bool mixed{};
    for (const auto& target : addresses("index_spacing"))
      if (const auto value = core::animation_base_value(sampled, target.owner, target.property)) {
        if (first && *first != *value) mixed = true;
        if (!first) first = value;
      }
    if (mixed) show_gradient_index_spacing(spacing_, std::nullopt);
    bindings_.refresh();
  };
}

void GradientRampWindowControls::refreshMixed() {
  if (refresh_mixed_) refresh_mixed_();
}

}  // namespace vecto::ui::windows
