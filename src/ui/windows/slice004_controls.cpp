#include "slice004_controls.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/geometry/generate.hpp"
#include "../numeric_field_factory.hpp"
#include "attribute_group_header.hpp"

namespace vecto::ui::windows {

Slice004Controls::Slice004Controls(core::EditorServices& editor, std::function<void()> changed,
                 std::function<void(QString)> failed, QWidget* parent)
  : QWidget(parent), editor_(editor), changed_(std::move(changed)),
      failed_(std::move(failed)) {
  setObjectName(QStringLiteral("booleanAttributes"));
  setAccessibleName(QStringLiteral("Live Boolean Attributes"));
  summary_ = new QLabel(this);
  summary_->setWordWrap(true);
  enabled_ = new MixedStateCheckBox(QStringLiteral("Enabled (bypass when off)"), this);
  enabled_->setObjectName(QStringLiteral("booleanEnabled"));
  enabled_->setTristate(true);
  mode_ = new QComboBox(this);
  mode_->setObjectName(QStringLiteral("booleanMode"));
  mode_->setAccessibleName(QStringLiteral("Live Boolean operation mode"));
  mode_->addItem(QStringLiteral("Union"), QStringLiteral("union"));
  mode_->addItem(QStringLiteral("Difference · first minus union of rest"),
                 QStringLiteral("difference"));
  mode_->addItem(QStringLiteral("Punch · push cut areas out the far side"),
                 QStringLiteral("punch"));
  mode_->addItem(QStringLiteral("Intersection"), QStringLiteral("intersection"));
  mode_->addItem(QStringLiteral("Exclude"), QStringLiteral("xor"));
  mode_->addItem(QStringLiteral("Compound · preserve operand contours"),
                 QStringLiteral("compound"));
  winding_label_ = new QLabel(QStringLiteral("Winding Order"), this);
  winding_label_->setObjectName(QStringLiteral("booleanWindingRuleLabel"));
  winding_ = new QComboBox(this);
  winding_->setObjectName(QStringLiteral("booleanWindingRule"));
  winding_label_->setBuddy(winding_);
  winding_->setAccessibleName(QStringLiteral("Compound winding order"));
  winding_->setToolTip(QStringLiteral(
      "Non-Zero uses contour direction; Even-Odd alternates fill at each crossing"));
  winding_->addItem(QStringLiteral("Non-Zero"), QStringLiteral("non-zero"));
  winding_->addItem(QStringLiteral("Even-Odd"), QStringLiteral("even-odd"));
  const core::BooleanIntent defaults;
  punch_title_ = new AttributeGroupTitle(QStringLiteral("Punch Options"), this);
  direction_ = ui::make_numeric_field(QStringLiteral("Direction"), defaults.punch_direction,
      {.object_name = QStringLiteral("booleanPunchDirection"),
       .accessible_name = QStringLiteral("Punch direction"), .minimum = -3600.0,
       .maximum = 3600.0, .decimals = 1, .step = 1.0, .keyboard_tracking = false,
       .suffix = QStringLiteral("°")}, this);
  direction_->editor()->setToolTip(QStringLiteral(
      "Push direction, clockwise from right; with Use Motion only for cutters without keyed movement"));
  use_motion_ = new MixedStateCheckBox(QStringLiteral("Use cutter motion"), this);
  use_motion_->setObjectName(QStringLiteral("booleanPunchUseMotion"));
  use_motion_->setTristate(true);
  exit_label_ = new QLabel(QStringLiteral("Exit"), this);
  exit_ = new QComboBox(this);
  exit_->setObjectName(QStringLiteral("booleanPunchExit"));
  exit_->setAccessibleName(QStringLiteral("Punch exit"));
  exit_label_->setBuddy(exit_);
  exit_->addItem(QStringLiteral("First boundary"), QStringLiteral("first"));
  exit_->addItem(QStringLiteral("Through object"), QStringLiteral("through"));
  output_label_ = new QLabel(QStringLiteral("Output"), this);
  output_ = new QComboBox(this);
  output_->setObjectName(QStringLiteral("booleanPunchOutput"));
  output_->setAccessibleName(QStringLiteral("Punch output"));
  output_label_->setBuddy(output_);
  output_->addItem(QStringLiteral("Bulge · merge into object"), QStringLiteral("bulge"));
  output_->addItem(QStringLiteral("Slug · separate pieces"), QStringLiteral("slug"));
  top_fill_ = new MixedStateCheckBox(QStringLiteral("Boolean top base fill"), this);
  top_fill_->setObjectName(QStringLiteral("booleanTopFillEnabled"));
  top_fill_->setTristate(true);
  bind_property_reset(enabled_, [this, value = defaults.enabled] {
    apply({std::string(core::kNodeEnabled), value});
  });
  // A new Boolean's top fill starts disabled.
  bind_property_reset(top_fill_, [this] {
    apply({std::string(core::kBooleanBaseFillEnabled), false});
  });
  bind_property_reset(mode_, [this, value = std::string(core::boolean_mode_name(defaults.mode))] {
    apply({std::string(core::kBooleanMode), value});
  });
  bind_property_reset(winding_, [this, value = std::string(core::compound_winding_rule_name(defaults.compound_winding_rule))] {
    apply({std::string(core::kBooleanCompoundWindingRule), value});
  });
  bind_property_reset(use_motion_, [this, value = defaults.punch_use_motion] {
    apply({std::string(core::kBooleanPunchUseMotion), value});
  });
  bind_property_reset(exit_, [this, value = std::string(core::punch_exit_name(defaults.punch_exit))] {
    apply({std::string(core::kBooleanPunchExit), value});
  });
  bind_property_reset(output_, [this, value = std::string(core::punch_output_name(defaults.punch_output))] {
    apply({std::string(core::kBooleanPunchOutput), value});
  });
  for (const auto& [field, property] : {
      std::pair<QWidget*, std::string_view>{mode_, core::kBooleanMode},
      {winding_, core::kBooleanCompoundWindingRule},
      {use_motion_, core::kBooleanPunchUseMotion},
      {exit_, core::kBooleanPunchExit},
      {output_, core::kBooleanPunchOutput},
      {top_fill_, core::kBooleanBaseFillEnabled}})
    bindings_.leading(editor_, field, {.animatable=true, .property=std::string(property)},
                      changed_, failed_, this);
  direction_->setLeadingWidget(bindings_.leading(editor_, direction_->editor(),
      {.animatable=true, .property=std::string(core::kBooleanPunchDirection)}, changed_, failed_, direction_));
  auto* direction = direction_->editor();
  connect(direction, &QDoubleSpinBox::valueChanged, this, [this](double value) {
    if (refreshing_ || !gesture_.begin("Set Punch Direction")) return;
    gesture_.check(editor_.properties.stream_properties(
        {{std::string(core::kBooleanPunchDirection), value}}));
  });
  connect(direction, &QDoubleSpinBox::editingFinished, this, [this] { gesture_.commit(); });
  direction->setEditingCanceledCallback([this] { gesture_.cancel(); });
  connect(use_motion_, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState state) {
    if (refreshing_ || state == Qt::PartiallyChecked) return;
    apply({std::string(core::kBooleanPunchUseMotion), state == Qt::Checked});
  });
  for (auto* combo : {exit_, output_})
    connect(combo, &QComboBox::currentIndexChanged, this, [this, combo](int index) {
      if (refreshing_ || index < 0) return;
      apply({std::string(combo == exit_ ? core::kBooleanPunchExit : core::kBooleanPunchOutput),
             combo->itemData(index).toString().toStdString()});
    });
  connect(enabled_, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState state) {
    if (refreshing_ || state == Qt::PartiallyChecked) return;
    apply({std::string(core::kNodeEnabled), state == Qt::Checked});
  });
  connect(top_fill_, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState state) {
    if (refreshing_ || state == Qt::PartiallyChecked) return;
    apply({std::string(core::kBooleanBaseFillEnabled), state == Qt::Checked});
  });
  connect(mode_, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (refreshing_ || index < 0) return;
    apply({std::string(core::kBooleanMode),
           mode_->itemData(index).toString().toStdString()});
  });
  connect(winding_, &QComboBox::currentIndexChanged, this, [this](int index) {
    if (refreshing_ || index < 0) return;
    apply({std::string(core::kBooleanCompoundWindingRule),
           winding_->itemData(index).toString().toStdString()});
  });
}

void Slice004Controls::refresh() {
  refreshing_ = true;
  auto find = [&](std::string_view id) -> std::optional<core::PropertyDescriptor> {
    const auto values = editor_.properties.common_properties(id);
    const auto found = std::ranges::find(values, std::string(id),
                                         &core::PropertyDescriptor::id);
    return found == values.end() ? std::nullopt : std::optional{*found};
  };
  const auto mode = find(core::kBooleanMode);
  mode_->setEnabled(mode.has_value());
  set_combo_choice(*mode_, mode ? &*mode : nullptr);
  const bool compound_active = mode && !mode->mixed && mode->common_value &&
      std::get<std::string>(*mode->common_value) == "compound";
  const auto winding = find(core::kBooleanCompoundWindingRule);
  winding_label_->setVisible(compound_active);
  winding_->setVisible(compound_active);
  winding_->setEnabled(compound_active && winding.has_value());
  winding_->setPlaceholderText(winding && winding->mixed
      ? QStringLiteral("—") : QString{});
  winding_->setCurrentIndex(-1);
  if (winding && winding->common_value) {
    winding_->setCurrentIndex(winding_->findData(
        QString::fromStdString(std::get<std::string>(*winding->common_value))));
  }
  const bool punch_active = mode && !mode->mixed && mode->common_value &&
      std::get<std::string>(*mode->common_value) == "punch";
  for (QWidget* widget : std::initializer_list<QWidget*>{
           punch_title_, direction_, use_motion_, exit_label_, exit_, output_label_, output_})
    widget->setVisible(punch_active);
  if (punch_active) {
    const auto direction = find(core::kBooleanPunchDirection);
    direction_->setEnabled(direction.has_value());
    if (!gesture_)
      set_numeric_mixed(*direction_->editor(), direction && direction->mixed,
          direction && direction->common_value
              ? std::optional{std::get<double>(*direction->common_value)} : std::nullopt);
    const auto motion = find(core::kBooleanPunchUseMotion);
    use_motion_->setEnabled(motion.has_value());
    use_motion_->setCheckState(!motion || motion->mixed || !motion->common_value
        ? Qt::PartiallyChecked
        : std::get<bool>(*motion->common_value) ? Qt::Checked : Qt::Unchecked);
    for (const auto& [combo, property] : {std::pair{exit_, core::kBooleanPunchExit},
                                          std::pair{output_, core::kBooleanPunchOutput}}) {
      const auto value = find(property);
      combo->setEnabled(value.has_value());
      set_combo_choice(*combo, value ? &*value : nullptr);
    }
  }
  layout_rows();
  const auto enabled = find(core::kNodeEnabled);
  enabled_->setEnabled(enabled.has_value());
  enabled_->setCheckState(!enabled || enabled->mixed ? Qt::PartiallyChecked :
      std::get<bool>(*enabled->common_value) ? Qt::Checked : Qt::Unchecked);
  enabled_->setVisible(false);  // Enabled/bypass belongs to the Basic tab.
  const auto top = find(core::kBooleanBaseFillEnabled);
  top_fill_->setEnabled(top.has_value());
  top_fill_->setCheckState(!top || top->mixed ? Qt::PartiallyChecked :
      std::get<bool>(*top->common_value) ? Qt::Checked : Qt::Unchecked);
  std::size_t operands{};
  for (const auto& id : editor_.session.inspected_selection().ordered) {
    if (const auto* boolean = editor_.session.document().find_boolean(id))
      operands += boolean->children.size();
  }
  QString text = mode
      ? QStringLiteral("%1 ordered operands").arg(operands)
      : QStringLiteral("No compatible live Booleans");
  if (mode && mode->mixed) text += QStringLiteral(" · mixed modes");
  if (operands < (mode ? mode->eligible * 2 : 2))
    text += QStringLiteral("\n⚠ Incomplete input: fewer than two operands");
  if (const auto& warning = editor_.evaluation.evaluation_warning(); warning && warning->owner &&
      std::ranges::find(editor_.session.inspected_selection().ordered, *warning->owner) !=
          editor_.session.inspected_selection().ordered.end()) {
    text += QStringLiteral("\n⚠ ") + QString::fromStdString(warning->detail);
    if (warning->stale_cache) text += QStringLiteral(" · stale last-valid result");
  }
  summary_->setText(text); summary_->setAccessibleDescription(text);
  bindings_.refresh();
  refreshing_ = false;
}

void Slice004Controls::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  layout_rows();
}

// Mode-specific rows stack between the mode and the top fill switch.
void Slice004Controls::layout_rows() {
  const int width = this->width(), field = std::max(0, width - 98);
  summary_->setGeometry(0, 0, width, 74);
  enabled_->setGeometry(0, 78, width, 0);
  mode_->setGeometry(0, 78, width, 30);
  int y = 114;
  const auto labelled = [&](QLabel* label, QWidget* control) {
    label->setGeometry(0, y, 94, 30);
    control->setGeometry(98, y, field, 30);
    y += 36;
  };
  if (!winding_->isHidden()) labelled(winding_label_, winding_);
  if (!direction_->isHidden()) {
    punch_title_->setGeometry(0, y, width, 30);
    y += 34;
    direction_->setGeometry(0, y, width, 30);
    y += 36;
    use_motion_->setGeometry(0, y, width, 28);
    y += 34;
    labelled(exit_label_, exit_);
    labelled(output_label_, output_);
  }
  top_fill_->setGeometry(0, y, width, 28);
  setMinimumHeight(std::max(180, y + 30));
}

void Slice004Controls::apply(core::PropertyEdit edit) {
  const auto result = editor_.properties.set_properties({std::move(edit)}, "Set Boolean Property");
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else changed_();
}

}  // namespace vecto::ui::windows
