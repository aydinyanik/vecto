#include "setup_condition_controls.hpp"
#include "attribute_help.hpp"
#include "property_reset.hpp"
#include "../numeric_field.hpp"
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>
namespace vecto::ui::windows {
SetupConditionControls::SetupConditionControls(std::function<void()> changed, QWidget* parent)
    : QWidget(parent), changed_(std::move(changed)) {
  auto* layout = new QVBoxLayout(this); layout->setContentsMargins(0, 0, 0, 0);
  mode_ = new QComboBox(this); mode_->addItems({QStringLiteral("Show when all match"), QStringLiteral("Show when any matches")});
  initialize_property(mode_, 0);
  bind_attribute_help(mode_, QStringLiteral("library.setup_preset.condition_mode")); layout->addWidget(mode_);
  rows_ = new QWidget(this); column_ = new QVBoxLayout(rows_); column_->setContentsMargins(0, 0, 0, 0); layout->addWidget(rows_);
  auto* add = new QPushButton(QStringLiteral("Add condition"), this); layout->addWidget(add);
  bind_attribute_help(add, QStringLiteral("library.setup_preset.condition_add"));
  connect(mode_, &QComboBox::currentIndexChanged, this, [this](int index) { if (!loading_) { draft_.show_any = index == 1; changed_(); } });
  connect(add, &QPushButton::clicked, this, [this] {
    if (properties_.empty()) return;
    draft_.show_when.push_back({properties_.front().id, core::CustomPropertyComparison::equal, properties_.front().neutral});
    rebuild(); changed_();
  });
}
void SetupConditionControls::set_group(const core::CustomPropertyGroup& group, const application::SetupInterface& controls) {
  draft_ = group; properties_.clear();
  for (const auto& widget : controls.widgets)
    if (widget.property.type == core::CustomPropertyType::number || widget.property.type == core::CustomPropertyType::boolean || widget.property.type == core::CustomPropertyType::choice)
      properties_.push_back(widget.property);
  rebuild();
}
void SetupConditionControls::apply(core::CustomPropertyGroup& group) const { group.show_any = draft_.show_any; group.show_when = draft_.show_when; }
void SetupConditionControls::rebuild() {
  loading_ = true; mode_->setCurrentIndex(draft_.show_any ? 1 : 0);
  while (auto* item = column_->takeAt(0)) { if (auto* widget = item->widget()) { widget->hide(); widget->deleteLater(); } delete item; }
  for (std::size_t index = 0; index < draft_.show_when.size(); ++index) {
    const auto& condition = draft_.show_when[index];
    auto* row = new QWidget(rows_); auto* layout = new QVBoxLayout(row); layout->setContentsMargins(0, 0, 0, 0);
    auto* line = new QHBoxLayout; layout->addLayout(line);
    auto* control = new QComboBox(row); auto* comparison = new QComboBox(row);
    bind_attribute_help(control, QStringLiteral("library.setup_preset.condition_control"));
    bind_attribute_help(comparison, QStringLiteral("library.setup_preset.condition_comparison"));
    for (const auto& property : properties_) control->addItem(QString::fromStdString(property.name), QString::fromStdString(property.id.text()));
    const auto found = std::ranges::find(properties_, condition.control, &core::CustomProperty::id);
    control->setCurrentIndex(found == properties_.end() ? -1 : int(found - properties_.begin()));
    comparison->addItems({QStringLiteral("Equals"), QStringLiteral("Does not equal")});
    if (found != properties_.end() && found->type == core::CustomPropertyType::number)
      comparison->addItems({QStringLiteral("Less than"), QStringLiteral("At most"), QStringLiteral("Greater than"), QStringLiteral("At least")});
    comparison->setCurrentIndex(int(condition.comparison)); line->addWidget(control, 1); line->addWidget(comparison);
    initialize_property(comparison, 0);
    auto* remove = new QPushButton(QStringLiteral("Remove"), row); line->addWidget(remove);
    bind_attribute_help(remove, QStringLiteral("library.setup_preset.condition_remove"));
    connect(remove, &QPushButton::clicked, this, [this, index] { draft_.show_when.erase(draft_.show_when.begin() + std::ptrdiff_t(index)); rebuild(); changed_(); });
    connect(control, &QComboBox::currentIndexChanged, this, [this, index](int selected) {
      if (loading_ || selected < 0) return;
      draft_.show_when[index] = {properties_[std::size_t(selected)].id, core::CustomPropertyComparison::equal, properties_[std::size_t(selected)].neutral}; rebuild(); changed_();
    });
    connect(comparison, &QComboBox::currentIndexChanged, this, [this, index](int selected) {
      if (!loading_ && selected >= 0) { draft_.show_when[index].comparison = static_cast<core::CustomPropertyComparison>(selected); changed_(); }
    });
    if (found != properties_.end() && found->type == core::CustomPropertyType::number) {
      auto* value = new NumericField(QStringLiteral("Value"), std::get_if<double>(&condition.value) ? std::get<double>(condition.value) : 0., row);
      value->editor()->setRange(-1e9, 1e9); value->editor()->setDecimals(4);
      value->editor()->setDefaultValue(0.);
      bind_attribute_help(value, QStringLiteral("library.setup_preset.condition_value")); bind_attribute_help(value->editor(), QStringLiteral("library.setup_preset.condition_value"));
      layout->addWidget(value);
      connect(value->editor(), &QDoubleSpinBox::valueChanged, this, [this, index](double value) { if (!loading_) { draft_.show_when[index].value = value; changed_(); } });
    } else if (found != properties_.end()) {
      auto* value = new QComboBox(row);
      bind_attribute_help(value, QStringLiteral("library.setup_preset.condition_value")); layout->addWidget(value);
      if (found->type == core::CustomPropertyType::boolean) { value->addItems({QStringLiteral("Off"), QStringLiteral("On")}); value->setCurrentIndex(std::get_if<bool>(&condition.value) && std::get<bool>(condition.value) ? 1 : 0); }
      else { for (const auto& option : found->options) value->addItem(QString::fromStdString(option)); if (const auto* option = std::get_if<std::string>(&condition.value)) value->setCurrentText(QString::fromStdString(*option)); }
      const bool flag = found->type == core::CustomPropertyType::boolean;
      initialize_property(value, 0);
      connect(value, &QComboBox::currentIndexChanged, this, [this, index, flag, value](int selected) {
        if (!loading_ && selected >= 0) { draft_.show_when[index].value = flag ? core::AnimationValue{selected == 1} : core::AnimationValue{value->currentText().toStdString()}; changed_(); }
      });
    }
    column_->addWidget(row);
  }
  loading_ = false;
}
}
