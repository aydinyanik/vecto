#include "fill_curvature_controls.hpp"

#include "property_reset.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/material_animation.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtWidgets/QVBoxLayout>

#include <algorithm>

namespace vecto::ui::windows {
namespace {

// Ranges, defaults and display scale of a shared curvature number (curvature_properties.inc).
struct NumberRange final { double low, high, initial, scale; };
NumberRange number_range(std::string_view name) {
#define VECTO_CURVATURE_NUMBER(S, M, LABEL, LOW, HIGH, SCALE) \
  if (name == "curvature." S) return {LOW * SCALE, HIGH * SCALE, core::CurvatureSettings{}.M * SCALE, SCALE};
#define VECTO_CURVATURE_CHOICE(S, M, LABEL, TYPE)
#include "vecto/core/curvature_properties.inc"
#undef VECTO_CURVATURE_NUMBER
#undef VECTO_CURVATURE_CHOICE
  return {0, 1, 0, 1};
}

// A base-value patch of one number in stored units.
core::MaterialProperties number_patch(std::string_view name, double value) {
  core::MaterialProperties patch;
#define VECTO_CURVATURE_NUMBER(S, M, LABEL, LOW, HIGH, SCALE) \
  if (name == "curvature." S) patch.curvature_##M = value;
#define VECTO_CURVATURE_CHOICE(S, M, LABEL, TYPE)
#include "vecto/core/curvature_properties.inc"
#undef VECTO_CURVATURE_NUMBER
#undef VECTO_CURVATURE_CHOICE
  return patch;
}

double number_value(const core::CurvatureSettings& settings, std::string_view name) {
#define VECTO_CURVATURE_NUMBER(S, M, LABEL, LOW, HIGH, SCALE) \
  if (name == "curvature." S) return settings.M;
#define VECTO_CURVATURE_CHOICE(S, M, LABEL, TYPE)
#include "vecto/core/curvature_properties.inc"
#undef VECTO_CURVATURE_NUMBER
#undef VECTO_CURVATURE_CHOICE
  return 0.0;
}

}  // namespace

FillCurvatureControls::FillCurvatureControls(Callbacks callbacks, QWidget* parent)
    : QWidget(parent), callbacks_(std::move(callbacks)) {
  setObjectName(QStringLiteral("FillCurvatureControls"));
  form_ = new QFormLayout(this);
  form_->setContentsMargins(0, 0, 0, 0);
  using core::CurvatureMode, core::CurvatureSide, core::CurvatureOcclusionSources, core::CurvatureRampMapping;
  const auto patch = [this](core::MaterialProperties value) {
    if (!refreshing_ && callbacks_.material_changed) callbacks_.material_changed(value);
  };
  source_ = new ObjectReferencePicker({callbacks_.source, callbacks_.object_name, callbacks_.object_at_global}, this);
  source_->setObjectName(QStringLiteral("FillCurvatureSource"));
  source_->setAccessibleName(QStringLiteral("Curvature Fill source object"));
  source_->setLabels(QStringLiteral("Source"), QStringLiteral("Self"),
      QStringLiteral("Drop an Object Manager row or pick an object; clear uses the fill's own shape"),
      QStringLiteral("Use the fill's own shape"));
  form_->addRow(QStringLiteral("Source"), source_);
  add_choice(QStringLiteral("Ramp Mapping"), "curvature.mapping",
      {{QStringLiteral("Influence"), int(CurvatureRampMapping::influence)},
       {QStringLiteral("Signed"), int(CurvatureRampMapping::signed_lobes)}},
      [patch](int value) { patch({.curvature_mapping = CurvatureRampMapping(value)}); });
  add_choice(QStringLiteral("Normals"), "curvature.mode",
      {{QStringLiteral("Regular (Concave)"), int(CurvatureMode::concave)}, {QStringLiteral("Invert Normal (Convex)"), int(CurvatureMode::convex)},
       {QStringLiteral("Both"), int(CurvatureMode::both)}},
      [patch](int value) { patch({.curvature_mode = CurvatureMode(value)}); });
  add_number(QStringLiteral("Distance"), "curvature.occlusion_distance", 1.0, 1.0, 2);
  add_number(QStringLiteral("Spread"), "curvature.spread", 1.0, 0.01, 3);
  add_number(QStringLiteral("Concave Strength"), "curvature.concave_strength", 100.0, 1.0, 1);
  add_number(QStringLiteral("Convex Strength"), "curvature.convex_strength", 100.0, 1.0, 1);
  add_number(QStringLiteral("Threshold"), "curvature.threshold", 100.0, 1.0, 1);
  add_number(QStringLiteral("Falloff"), "curvature.falloff", 1.0, 0.1, 2);
  add_choice(QStringLiteral("Side"), "curvature.side",
      {{QStringLiteral("Inside"), int(CurvatureSide::inside)}, {QStringLiteral("Outside"), int(CurvatureSide::outside)},
       {QStringLiteral("Both"), int(CurvatureSide::both)}},
      [patch](int value) { patch({.curvature_side = CurvatureSide(value)}); });
  add_number(QStringLiteral("Bias"), "curvature.bias", 1.0, 0.1, 2);
  add_choice(QStringLiteral("Occlusion Sources"), "curvature.occlusion_sources",
      {{QStringLiteral("Self"), int(CurvatureOcclusionSources::self)},
       {QStringLiteral("Other Sources"), int(CurvatureOcclusionSources::other_sources)},
       {QStringLiteral("Both"), int(CurvatureOcclusionSources::both)}},
      [patch](int value) { patch({.curvature_occlusion_sources = CurvatureOcclusionSources(value)}); });
  occluders_ = new QWidget(this);
  occluders_->setObjectName(QStringLiteral("FillCurvatureOccluders"));
  occluders_->setAccessibleName(QStringLiteral("Curvature Fill occluders"));
  auto* layout = new QVBoxLayout(occluders_);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(5);
  bind_property_reset(occluders_, [this] { if (callbacks_.occluders) callbacks_.occluders(std::nullopt, std::nullopt); });
  form_->addRow(QStringLiteral("Occluders"), occluders_);
  rebuild_occluders({});
}

QComboBox* FillCurvatureControls::add_choice(QString label, std::string name,
    std::vector<std::pair<QString, int>> items, std::function<void(int)> apply) {
  auto* combo = new QComboBox(this);
  for (const auto& [text, value] : items) combo->addItem(text, value);
  combo->setObjectName(QStringLiteral("FillCurvature") + QString(label).remove(QLatin1Char(' ')));
  combo->setAccessibleName(QStringLiteral("Curvature ") + label);
  connect(combo, &QComboBox::activated, this, [combo, apply = std::move(apply)](int index) {
    if (index >= 0) apply(combo->itemData(index).toInt());
  });
  // Control-owned default: the shared intent default, never the displayed value.
  const core::FillMaterialIntent defaults;
  const int initial = name == "curvature.mapping" ? int(defaults.curvature_mapping)
      : name == "curvature.mode" ? int(defaults.curvature.mode)
      : name == "curvature.side" ? int(defaults.curvature.side) : int(defaults.curvature.occlusion_sources);
  bind_combo_default(combo, combo->findData(initial));
  form_->addRow(label, combo);
  choices_.push_back({std::move(name), combo});
  return combo;
}

void FillCurvatureControls::add_number(QString label, std::string name, double scale, double step, int decimals) {
  const auto range = number_range(name);
  auto* field = new ScrubbableDoubleSpinBox(this);
  field->setRange(range.low, range.high);
  field->setDecimals(decimals);
  field->setSingleStep(step);
  field->setScrubStep(step);
  field->setDefaultValue(range.initial);
  field->setValue(range.initial);
  if (name == "curvature.spread") field->setToolTip(QStringLiteral(
      "Concentrates AO rays around the normal: 0 is a tight ray; 1 covers the full hemisphere."));
  if (name == "curvature.occlusion_distance") field->setToolTip(QStringLiteral(
      "Maximum AO ray length in document units. Zero disables the response."));
  if (scale > 1.0) field->setSuffix(QStringLiteral("%"));
  field->setObjectName(QStringLiteral("FillCurvature") + QString(label).remove(QLatin1Char(' ')));
  field->setAccessibleName(QStringLiteral("Curvature ") + label);
  connect(field, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this, name, scale](double value) {
    if (refreshing_ || (callbacks_.begin_gesture && !callbacks_.begin_gesture())) return;
    if (callbacks_.material_changed) callbacks_.material_changed(number_patch(name, value / scale));
  });
  connect(field, &QDoubleSpinBox::editingFinished, this, [this] { if (callbacks_.finish_gesture) callbacks_.finish_gesture(); });
  field->setEditingCanceledCallback([this] { if (callbacks_.cancel_gesture) callbacks_.cancel_gesture(); });
  form_->addRow(label, field);
  numbers_.push_back({std::move(name), scale, field});
}

void FillCurvatureControls::rebuild_occluders(const std::vector<core::Uuid>& occluders) {
  shown_occluders_ = occluders;
  auto* layout = occluders_->layout();
  while (auto* item = layout->takeAt(0)) {
    if (auto* widget = item->widget()) widget->deleteLater();
    delete item;
  }
  const auto add = [&](std::optional<core::Uuid> entry) {
    auto* picker = new ObjectReferencePicker({
        .changed = [this, entry](std::optional<core::Uuid> next) {
          if (callbacks_.occluders && (entry || next)) callbacks_.occluders(entry, next);
        },
        .display_name = callbacks_.object_name,
        .object_at_global = callbacks_.object_at_global}, occluders_);
    picker->setObjectName(entry ? QStringLiteral("FillCurvatureOccluder") : QStringLiteral("FillCurvatureOccluderAdd"));
    picker->setLabels(QStringLiteral("Occluder"), entry ? QStringLiteral("None") : QStringLiteral("Add an occluder"),
        QStringLiteral("Drop an Object Manager row or pick an object on the canvas or in the Object Manager"),
        QStringLiteral("Remove this occluder"));
    picker->setReference(entry);
    if (!entry) picker->setClearWhenEmpty(true);
    layout->addWidget(picker);
  };
  for (const auto& entry : occluders) add(entry);
  add(std::nullopt);
}

void FillCurvatureControls::setMaterial(const core::FillMaterialIntent& material) {
  refreshing_ = true;
  for (const auto& number : numbers_) {
    const QSignalBlocker block(number.field);
    number.field->setValue(number_value(material.curvature, number.name) * number.scale);
  }
  const auto choice = [&](std::string_view name) -> int {
    const auto& s = material.curvature;
    if (name == "curvature.mapping") return int(material.curvature_mapping);
    if (name == "curvature.mode") return int(s.mode);
    if (name == "curvature.side") return int(s.side);
    return int(s.occlusion_sources);
  };
  for (const auto& [name, combo] : choices_) {
    const QSignalBlocker block(combo);
    combo->setCurrentIndex(combo->findData(choice(name)));
  }
  source_->setReference(material.curvature_source);
  if (material.curvature_occluders != shown_occluders_) rebuild_occluders(material.curvature_occluders);
  refreshing_ = false;
}

void FillCurvatureControls::configureAnimation(core::EditorServices& editor, NoiseAnimationAddresses addresses,
    std::function<void()> changed, std::function<void(QString)> failed) {
  const auto binding = [&](const std::string& name) {
    return AuthoredControlBinding{.animatable = true, .addresses = [addresses, name] { return addresses(name); }};
  };
  bindings_.formRow(editor, *form_, source_, binding("curvature.source"), changed, failed);
  for (const auto& number : numbers_) bindings_.formRow(editor, *form_, number.field, binding(number.name), changed, failed);
  for (const auto& choice : choices_) bindings_.formRow(editor, *form_, choice.combo, binding(choice.name), changed, failed);
  refresh_mixed_ = [this, &editor, addresses] {
    const auto& sampled = editor.session.displayed_document();
    for (const auto& number : numbers_) show_component_numeric_mixed(*number.field, sampled, addresses(number.name), number.scale);
    for (const auto& [name, combo] : choices_) {
      std::optional<core::AnimationValue> first;
      bool mixed{};
      for (const auto& target : addresses(name))
        if (const auto value = core::animation_base_value(sampled, target.owner, target.property)) {
          if (first && *first != *value) mixed = true;
          if (!first) first = value;
        }
      if (mixed) { const QSignalBlocker block(combo); combo->setCurrentIndex(-1); }
    }
    std::optional<core::AnimationValue> first;
    bool mixed{};
    for (const auto& target : addresses("curvature.source"))
      if (const auto value = core::animation_base_value(sampled, target.owner, target.property)) {
        if (first && *first != *value) mixed = true;
        if (!first) first = value;
      }
    source_->setMixed(mixed);
    source_->setClearWhenEmpty(mixed);
    bindings_.refresh();
  };
}

void FillCurvatureControls::refreshMixed() {
  if (refresh_mixed_) refresh_mixed_();
}

}  // namespace vecto::ui::windows
