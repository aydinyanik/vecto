#include "setup_mapping_controls.hpp"
#include "attribute_help.hpp"
#include "property_reset.hpp"
#include "spline_profile_editor.hpp"
#include "../numeric_field.hpp"
#include "vecto/core/graph_profiles.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/action_result.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QPushButton>
#include <algorithm>
namespace vecto::ui::windows {
namespace {
QDoubleSpinBox* field(QFormLayout* form, QWidget* host, const QString& label, const char* help) {
  auto* field = new NumericField(label, 0, host);
  field->editor()->setObjectName(QStringLiteral("SetupMapping") + QString(label).remove(QLatin1Char(' ')));
  field->editor()->setRange(-1e9, 1e9); field->editor()->setDecimals(4);
  bind_attribute_help(field, QString::fromLatin1(help)); bind_attribute_help(field->editor(), QString::fromLatin1(help));
  form->addRow(field); return field->editor();
}
}
SetupMappingControls::SetupMappingControls(core::EditorServices* editor, std::function<void()> changed, QWidget* parent)
    : QWidget(parent), changed_(std::move(changed)) {
  form_ = new QFormLayout(this); form_->setContentsMargins(0, 0, 0, 0);
  target_ = new QComboBox(this); mode_ = new QComboBox(this);
  target_->setObjectName(QStringLiteral("SetupMappingTarget"));
  mode_->setObjectName(QStringLiteral("SetupMappingMode"));
  bind_attribute_help(target_, QStringLiteral("library.setup_preset.mapping_target"));
  bind_attribute_help(mode_, QStringLiteral("library.setup_preset.mapping_mode"));
  mode_->addItems({QStringLiteral("Direct"), QStringLiteral("Remap"), QStringLiteral("Curve"), QStringLiteral("Per option")});
  initialize_property(mode_, 0);
  form_->addRow(QStringLiteral("Target"), target_); form_->addRow(QStringLiteral("Mapping"), mode_);
  input_min_ = field(form_, this, QStringLiteral("Input Min"), "library.setup_preset.mapping_input");
  input_max_ = field(form_, this, QStringLiteral("Input Max"), "library.setup_preset.mapping_input");
  output_min_ = field(form_, this, QStringLiteral("Output Min"), "library.setup_preset.mapping_output");
  output_max_ = field(form_, this, QStringLiteral("Output Max"), "library.setup_preset.mapping_output");
  if (editor) {
    curve_ = new SplineProfileEditor(*editor, SplineProfileEditor::Owner::deformer, {}, "curve-map",
        core::default_curve_map_profile(), 0, 1, {}, [](auto) {}, [] {}, [] {}, [](QString) {}, this,
        [this](const auto& points, bool) {
          if (target_->currentIndex() >= 0) draft_.mappings[std::size_t(target_->currentIndex())].curve = points;
          changed_(); return core::ActionResult{true, {}};
        }, core::default_curve_map_profile());
    curve_->setGestureCallbacks({[this] {
      if (target_->currentIndex() < 0) return false;
      curve_before_ = draft_.mappings[std::size_t(target_->currentIndex())].curve;
      return true;
    }, [this] { curve_before_.reset(); }, [this] {
      if (!curve_before_ || target_->currentIndex() < 0) return;
      draft_.mappings[std::size_t(target_->currentIndex())].curve = std::move(*curve_before_);
      curve_before_.reset(); changed_();
    }});
    bind_attribute_help(curve_, QStringLiteral("library.setup_preset.mapping_curve"));
    form_->addRow(curve_);
  }
  options_ = new QWidget(this); new QFormLayout(options_); form_->addRow(options_);
  connect(target_, &QComboBox::currentIndexChanged, this, [this] { if (!loading_) show_mapping(); });
  connect(mode_, &QComboBox::currentIndexChanged, this, [this] { if (!loading_) { store(); show_mapping(); } });
  for (auto* n : {input_min_, input_max_, output_min_, output_max_})
    connect(n, &QDoubleSpinBox::valueChanged, this, [this] { store(); });
  auto* remove = new QPushButton(QStringLiteral("Remove target"), this);
  bind_attribute_help(remove, QStringLiteral("library.setup_preset.remove_target")); form_->addRow(remove);
  connect(remove, &QPushButton::clicked, this, [this] {
    const auto index = target_->currentIndex(); if (index < 0) return;
    draft_.targets.erase(draft_.targets.begin() + index); draft_.mappings.erase(draft_.mappings.begin() + index);
    loading_ = true; target_->removeItem(index); loading_ = false; show_mapping(); changed_();
  });
}
void SetupMappingControls::set_widget(const application::SetupWidget& widget, const core::Document& document) {
  loading_ = true; const auto index = target_->currentIndex(); draft_ = widget;
  const bool numeric = widget.property.type == core::CustomPropertyType::number || widget.property.type == core::CustomPropertyType::boolean;
  const auto flags = [](bool enabled) { return enabled ? int(Qt::ItemIsEnabled | Qt::ItemIsSelectable) : 0; };
  mode_->setItemData(0, flags(widget.property.type != core::CustomPropertyType::choice), Qt::UserRole - 1);
  for (const int item : {1, 2}) mode_->setItemData(item, flags(numeric), Qt::UserRole - 1);
  mode_->setItemData(3, flags(widget.property.type == core::CustomPropertyType::choice), Qt::UserRole - 1);
  draft_.mappings.resize(draft_.targets.size()); target_->clear();
  for (const auto& target : draft_.targets) target_->addItem(QString::fromStdString(std::string(document.name_of(target.owner)) + " · " + target.property));
  target_->setCurrentIndex(std::clamp(index, 0, int(draft_.targets.size()) - (draft_.targets.empty() ? 0 : 1)));
  loading_ = false; setVisible(!draft_.targets.empty()); show_mapping();
}
void SetupMappingControls::apply(application::SetupWidget& widget) const {
  widget.targets = draft_.targets; widget.mappings = draft_.mappings;
  for (auto& mapping : widget.mappings)
    if (mapping.mode == application::SetupMappingMode::per_option) mapping.options.resize(widget.property.options.size());
}
void SetupMappingControls::store() {
  if (loading_ || target_->currentIndex() < 0) return;
  auto& m = draft_.mappings[std::size_t(target_->currentIndex())];
  m.mode = static_cast<application::SetupMappingMode>(mode_->currentIndex());
  m.input_min = input_min_->value(); m.input_max = input_max_->value(); m.output_min = output_min_->value(); m.output_max = output_max_->value();
  if (m.mode == application::SetupMappingMode::curve && m.curve.empty()) m.curve = core::default_curve_map_profile();
  if (m.mode == application::SetupMappingMode::per_option) m.options.resize(draft_.property.options.size());
  changed_();
}
void SetupMappingControls::show_mapping() {
  loading_ = true;
  const auto index = target_->currentIndex();
  if (index < 0) { loading_ = false; return; }
  const auto& m = draft_.mappings[std::size_t(index)]; mode_->setCurrentIndex(int(m.mode));
  input_min_->setValue(m.input_min); input_max_->setValue(m.input_max); output_min_->setValue(m.output_min); output_max_->setValue(m.output_max);
  const bool range = m.mode == application::SetupMappingMode::remap || m.mode == application::SetupMappingMode::curve;
  for (auto* n : {input_min_, input_max_, output_min_, output_max_}) form_->setRowVisible(n->parentWidget(), range);
  if (curve_) { form_->setRowVisible(curve_, m.mode == application::SetupMappingMode::curve); curve_->setProfile(m.curve.empty() ? core::default_curve_map_profile() : m.curve); }
  auto* options_form = static_cast<QFormLayout*>(options_->layout());
  while (options_form->rowCount()) options_form->removeRow(0);
  form_->setRowVisible(options_, m.mode == application::SetupMappingMode::per_option);
  for (std::size_t i = 0; i < m.options.size() && i < draft_.property.options.size(); ++i) {
    auto* n = field(options_form, options_, QString::fromStdString(draft_.property.options[i]), "library.setup_preset.mapping_option");
    n->setValue(m.options[i]);
    connect(n, &QDoubleSpinBox::valueChanged, this, [this, i](double value) {
      if (!loading_ && target_->currentIndex() >= 0) { draft_.mappings[std::size_t(target_->currentIndex())].options[i] = value; changed_(); }
    });
  }
  loading_ = false;
}
}
