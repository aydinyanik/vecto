#include "setup_interface_editor.hpp"
#include "setup_mapping_controls.hpp"
#include "setup_condition_controls.hpp"
#include "setup_path_controls.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "interface_layout_editor.hpp"
#include "menu_button.hpp"
#include "ui_icons.hpp"
#include "compact_appearance_color_control.hpp"
#include "../numeric_field.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/property_link.hpp"
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QStackedWidget>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>
#include <map>
#include <stdexcept>

namespace vecto::ui::windows {
namespace {
QString text(std::string_view value) { return QString::fromUtf8(value.data(), qsizetype(value.size())); }
QString type_name(core::CustomPropertyType type) {
  switch (type) {
    case core::CustomPropertyType::number: return QStringLiteral("Number");
    case core::CustomPropertyType::boolean: return QStringLiteral("Checkbox");
    case core::CustomPropertyType::choice: return QStringLiteral("Dropdown");
    case core::CustomPropertyType::color: return QStringLiteral("Color");
    case core::CustomPropertyType::path: return QStringLiteral("Path");
  }
  return {};
}
QDoubleSpinBox* number(QFormLayout& form, QWidget& parent, const QString& label, const char* help) {
  auto* field = new NumericField(label, 0, &parent);
  auto* editor = field->editor();
  editor->setRange(-1e9, 1e9);
  editor->setDecimals(4);
  bind_attribute_help(field, QString::fromLatin1(help));
  bind_attribute_help(editor, QString::fromLatin1(help));
  form.addRow(field);
  return editor;
}
QPushButton* tool(QHBoxLayout& row, QWidget& parent, QStringView icon, const QString& label, const char* help) {
  auto* button = new QPushButton(&parent);
  set_icon_button(button, icon, attribute_tooltip(QString::fromLatin1(help)), QSize(18, 18));
  button->setAccessibleName(label);
  button->setFixedSize(28, 28);
  bind_attribute_help(button, QString::fromLatin1(help));
  row.addWidget(button);
  return button;
}
}  // namespace

SetupInterfaceEditor::SetupInterfaceEditor(const core::Document& document, application::SetupInterface initial,
    QWidget& dialog, bool custom_mode, core::EditorServices* editor) : QObject(&dialog), document_(document), custom_mode_(custom_mode) {
  interface_pane_ = new QWidget(&dialog);
  auto* column = new QVBoxLayout(interface_pane_);
  column->setContentsMargins(0, 0, 0, 0);
  column->setSpacing(6);
  auto* toolbar = new QHBoxLayout;
  toolbar->setSpacing(6);
  connect(tool(*toolbar, *interface_pane_, u"folder", QStringLiteral("Add group"), "library.setup_preset.add_group"),
      &QPushButton::clicked, this, [this] { add_group(); });
  connect(tool(*toolbar, *interface_pane_, u"trash-2", QStringLiteral("Remove control or group"), "library.setup_preset.remove"),
      &QPushButton::clicked, this, [this] { remove(); });
  toolbar->addStretch();
  column->addLayout(toolbar);
  auto* add = new MenuButton(interface_pane_);
  add->setText(QStringLiteral("Add Control…"));
  add->setPopupMode(QToolButton::InstantPopup);
  bind_attribute_help(add, QStringLiteral("library.setup_preset.add_control"));
  auto* menu = new QMenu(add);
  menu->setToolTipsVisible(true);
  for (const auto type : {core::CustomPropertyType::number, core::CustomPropertyType::boolean,
                          core::CustomPropertyType::choice, core::CustomPropertyType::color, core::CustomPropertyType::path}) {
    auto* action = menu->addAction(type_name(type));
    action->setToolTip(attribute_tooltip(QStringLiteral("library.setup_preset.add_") +
        QString::fromUtf8(core::custom_property_type_name(type).data(), qsizetype(core::custom_property_type_name(type).size()))));
    connect(action, &QAction::triggered, this, [this, type] {
      add_control(type);
    });
  }
  add->setMenu(menu);
  toolbar->insertWidget(0, add);
  layout_ = new InterfaceLayoutEditor(interface_pane_);
  layout_->setObjectName(QStringLiteral("AssetSetupInterface"));
  bind_attribute_help(layout_, QStringLiteral("library.setup_preset.interface"));
  auto* scroll = new QScrollArea(interface_pane_);
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setWidget(layout_);
  column->addWidget(scroll);

  auto* settings_scroll = new QScrollArea(&dialog);
  settings_scroll->setWidgetResizable(true);
  settings_scroll->setFrameShape(QFrame::NoFrame);
  settings_pane_ = settings_scroll;
  auto* settings_content = new QWidget;
  settings_scroll->setWidget(settings_content);
  auto* settings_column = new QVBoxLayout(settings_content);
  settings_column->setContentsMargins(0, 0, 0, 0);
  stack_ = new QStackedWidget(settings_content);
  settings_column->addWidget(stack_);
  settings_column->addStretch(1);
  auto* empty = new QLabel(custom_mode_ ? QStringLiteral("Add a control or select one to edit its settings.") : QStringLiteral("Add a control, or use + next to an object to expose a parameter."), stack_);
  empty->setWordWrap(true);
  empty->setAlignment(Qt::AlignTop | Qt::AlignLeft);
  stack_->addWidget(empty);
  auto* widget_page = new QWidget(stack_);
  auto* form = new QFormLayout(widget_page);
  form->setContentsMargins(4, 0, 0, 0);
  form->setVerticalSpacing(6);
  label_ = new QLineEdit(widget_page);
  label_->setObjectName(QStringLiteral("AssetSetupWidgetLabel"));
  bind_attribute_help(label_, QStringLiteral("library.setup_preset.label"));
  form->addRow(QStringLiteral("Label"), label_);
  initial_ = number(*form, *widget_page, QStringLiteral("Default"), "library.setup_preset.default");
  flag_ = new QCheckBox(QStringLiteral("On by default"), widget_page);
  bind_attribute_help(flag_, QStringLiteral("library.setup_preset.default_on"));
  form->addRow(QStringLiteral("Default"), flag_);
  minimum_ = number(*form, *widget_page, QStringLiteral("Min"), "library.setup_preset.minimum");
  maximum_ = number(*form, *widget_page, QStringLiteral("Max"), "library.setup_preset.maximum");
  clamps_ = new QWidget(widget_page);
  auto* clamp_row = new QHBoxLayout(clamps_);
  clamp_row->setContentsMargins(0, 0, 0, 0);
  clamp_min_ = new QCheckBox(QStringLiteral("Clamp Min"), clamps_);
  clamp_max_ = new QCheckBox(QStringLiteral("Clamp Max"), clamps_);
  clamp_min_->setObjectName(QStringLiteral("InterfaceClampMin"));
  clamp_max_->setObjectName(QStringLiteral("InterfaceClampMax"));
  bind_attribute_help(clamp_min_, QStringLiteral("library.setup_preset.clamp_min"));
  bind_attribute_help(clamp_max_, QStringLiteral("library.setup_preset.clamp_max"));
  clamp_row->addWidget(clamp_min_); clamp_row->addWidget(clamp_max_); clamp_row->addStretch();
  form->addRow(clamps_);
  step_ = number(*form, *widget_page, QStringLiteral("Step"), "library.setup_preset.step");
  step_->setRange(0.0001, 1e6);
  decimals_ = number(*form, *widget_page, QStringLiteral("Decimals"), "library.setup_preset.decimals");
  decimals_->setRange(0, 6);
  decimals_->setDecimals(0);
  options_ = new QPlainTextEdit(widget_page);
  options_->setMaximumHeight(100);
  bind_attribute_help(options_, QStringLiteral("library.setup_preset.options"));
  form->addRow(QStringLiteral("Options"), options_);
  choice_ = new QComboBox(widget_page);
  bind_attribute_help(choice_, QStringLiteral("library.setup_preset.choice_default"));
  form->addRow(QStringLiteral("Default"), choice_);
  color_ = new CompactAppearanceColorControl(QStringLiteral("Default"), false,
      {[this] { color_before_ = color_->color(); return true; },
       [this](core::Color value) { color_->setColor(value); store_settings(); },
       [] {}, [this] { color_->setColor(color_before_); store_settings(); }, {}}, widget_page);
  bind_attribute_help(color_, QStringLiteral("library.setup_preset.color_default"));
  form->addRow(QStringLiteral("Default"), color_);
  path_ = new SetupPathSettings(document_, [this] { store_settings(); }, widget_page);
  form->addRow(QStringLiteral("Media sources"), path_);
  description_ = new QLineEdit(widget_page);
  description_->setPlaceholderText(QStringLiteral("Shown as the widget's tooltip"));
  bind_attribute_help(description_, QStringLiteral("library.setup_preset.description"));
  form->addRow(QStringLiteral("Description"), description_);
  drives_ = new QLabel(widget_page);
  drives_->setWordWrap(true);
  bind_attribute_help(drives_, QStringLiteral("library.setup_preset.drives"));
  form->addRow(QStringLiteral("Drives"), drives_);
  form->setRowVisible(drives_, !custom_mode_);
  auto* add_target = new QPushButton(QStringLiteral("Add target…"), widget_page); add_target_ = add_target;
  bind_attribute_help(add_target, QStringLiteral("library.setup_preset.add_target"));
  form->addRow(add_target); form->setRowVisible(add_target, !custom_mode_);
  mappings_ = new SetupMappingControls(editor, [this] { store_settings(); }, widget_page);
  form->addRow(mappings_);
  connect(add_target, &QPushButton::clicked, this, [this, add_target] {
    const auto selected = layout_->selected_id(); if (!selected || layout_->selected_group()) return;
    QMenu objects(add_target); objects.setToolTipsVisible(true);
    for (const auto& owner : document_.visible_order()) {
      auto* action = objects.addAction(text(document_.name_of(owner)));
      action->setToolTip(attribute_tooltip(QStringLiteral("library.setup_preset.add_target")));
      connect(action, &QAction::triggered, this, [this, selected, owner, add_target] {
        binding_control_ = selected; pick(owner, *add_target); binding_control_.reset();
      });
    }
    objects.exec(add_target->mapToGlobal(QPoint(0, add_target->height())));
  });
  stack_->addWidget(widget_page);
  auto* group_page = new QWidget(stack_);
  auto* group_form = new QFormLayout(group_page);
  title_ = new QLineEdit(group_page);
  bind_attribute_help(title_, QStringLiteral("library.setup_preset.group_title"));
  group_form->addRow(QStringLiteral("Title"), title_);
  collapsed_ = new QCheckBox(QStringLiteral("Collapsed by default"), group_page);
  bind_attribute_help(collapsed_, QStringLiteral("library.setup_preset.group_collapsed"));
  group_form->addRow(QString{}, collapsed_);
  conditions_ = new SetupConditionControls([this] { store_settings(); }, group_page);
  group_form->addRow(conditions_);
  stack_->addWidget(group_page);
  settings_pane_->setMinimumWidth(240);

  for (auto* field : {initial_, minimum_, maximum_, step_, decimals_})
    connect(field, &QDoubleSpinBox::valueChanged, this, [this] { store_settings(); });
  for (auto* field : {label_, description_, title_})
    connect(field, &QLineEdit::textChanged, this, [this] { store_settings(); });
  for (auto* box : {flag_, collapsed_, clamp_min_, clamp_max_})
    connect(box, &QCheckBox::toggled, this, [this] { store_settings(); });
  connect(options_, &QPlainTextEdit::textChanged, this, [this] { store_settings(); });
  connect(choice_, &QComboBox::currentIndexChanged, this, [this] { store_settings(); });
  for (auto& group : initial.groups) group.asset_interface = !custom_mode_;
  for (auto& widget : initial.widgets) widget.property.asset_interface = !custom_mode_;
  layout_->set_controls(std::move(initial));
  sync_model();
  layout_->changed_selection = [this] { sync_model(); show_settings(); };
  layout_->layout_changed = [this] { sync_model(); };
  show_settings();
}

SetupInterfaceEditor::~SetupInterfaceEditor() {
  // The dialog owns the widgets and outlives this draft controller.
  color_->cancelEditing();
  layout_->changed_selection = {};
  layout_->layout_changed = {};
}

void SetupInterfaceEditor::sync_model() {
  widgets_.clear(); groups_.clear();
  const auto model = layout_->controls();
  for (const auto& widget : model.widgets) widgets_.emplace(widget.property.id.text(), widget);
  for (const auto& group : model.groups) groups_.emplace(group.id.text(), group);
}

QString SetupInterfaceEditor::target_text(const core::AnimationPropertyAddress& target) const {
  QString label = text(target.property);
  if (const auto spec = core::graph_property(document_, target.owner, target.property)) label = text(spec->label);
  return text(document_.name_of(target.owner)) + QStringLiteral(" › ") + label;
}

std::optional<QString> SetupInterfaceEditor::driver_of(const core::AnimationPropertyAddress& target) const {
  for (const auto& [id, widget] : widgets_)
    if (std::ranges::find(widget.targets, target) != widget.targets.end()) return text(widget.property.name);
  return std::nullopt;
}

QString SetupInterfaceEditor::unique_label(QString label) const {
  const auto taken = [&](const QString& candidate) {
    return std::ranges::any_of(widgets_, [&](const auto& entry) { return text(entry.second.property.name) == candidate; });
  };
  if (!taken(label)) return label;
  for (int n = 2;; ++n)
    if (const auto candidate = label + QStringLiteral(" %1").arg(n); !taken(candidate)) return candidate;
}

void SetupInterfaceEditor::pick(const core::Uuid& owner, QWidget& anchor) {
  QMenu menu(&anchor);
  menu.setToolTipsVisible(true);
  std::map<std::string, QMenu*> groups;
  std::vector<QMenu*> order;
  const auto submenu = [&](const std::string& group) {
    const auto found = groups.find(group);
    if (found != groups.end()) return found->second;
    auto* created = menu.addMenu(group.empty() ? QStringLiteral("Object") : text(group));
    created->setToolTipsVisible(true);
    groups.emplace(group, created);
    return created;
  };
  const auto offer = [&](const std::string& group, const std::string& property, const QString& label) {
    const core::AnimationPropertyAddress target{owner, property};
    const auto refusal = application::setup_target_refusal(document_, target);
    if (refusal && !refusal->starts_with("Already driven")) return;  // Not a widget type yet.
    auto* action = submenu(group)->addAction(label);
    if (const auto driver = driver_of(target)) {
      action->setEnabled(false);
      action->setToolTip(QStringLiteral("Already exposed as '%1'").arg(*driver));
    } else if (refusal) {
      action->setEnabled(false);
      action->setToolTip(text(*refusal));
    } else if (binding_control_) {
      const auto type = widgets_.at(binding_control_->text()).property.type;
      const auto spec = core::property_link_target(document_, target.owner, target.property);
      const bool compatible = spec && ((spec->type == core::AnimationValueType::number && type != core::CustomPropertyType::color && type != core::CustomPropertyType::path) ||
          (spec->type == core::AnimationValueType::boolean && type == core::CustomPropertyType::boolean) ||
          (spec->type == core::AnimationValueType::color && type == core::CustomPropertyType::color));
      if (!compatible) {
        action->setEnabled(false);
        action->setToolTip(QStringLiteral("This parameter's type is incompatible with the selected control."));
      }
    }
    connect(action, &QAction::triggered, this, [this, target, label] {
      if (binding_control_) {
        auto& widget = widgets_.at(binding_control_->text());
        widget.targets.push_back(target); widget.mappings.resize(widget.targets.size());
        if (widget.property.type == core::CustomPropertyType::choice) {
          widget.mappings.back().mode = application::SetupMappingMode::per_option;
          widget.mappings.back().options.resize(widget.property.options.size());
        } else if (widget.property.type == core::CustomPropertyType::boolean) {
          const auto spec = core::property_link_target(document_, target.owner, target.property);
          if (spec && spec->type == core::AnimationValueType::number)
            widget.mappings.back().mode = application::SetupMappingMode::remap;
        }
        layout_->update_widget(widget); show_settings();
      } else if (auto widget = application::make_setup_widget(document_, target, unique_label(label).toStdString()))
        add_widget(std::move(*widget));
    });
  };
  for (const auto& spec : core::graph_properties(document_, owner)) {
    if (spec.resource != core::GraphResourceType::none) continue;
    if (spec.second.empty()) offer(spec.group, spec.id, text(spec.label));
    else {
      offer(spec.group, spec.id, text(spec.label) + QStringLiteral(" X"));
      offer(spec.group, spec.second, text(spec.label) + QStringLiteral(" Y"));
    }
  }
  if (menu.isEmpty()) menu.addAction(QStringLiteral("No parameters can be exposed yet"))->setEnabled(false);
  menu.exec(anchor.mapToGlobal(QPoint(0, anchor.height())));
}

void SetupInterfaceEditor::add_control(core::CustomPropertyType type) {
  add_widget({core::make_custom_property(type, unique_label(type_name(type)).toStdString()), {}});
}

void SetupInterfaceEditor::add_widget(application::SetupWidget widget) {
  widget.property.asset_interface = !custom_mode_;
  layout_->add_widget(std::move(widget));
  sync_model(); show_settings();
}

void SetupInterfaceEditor::add_group() {
  core::CustomPropertyGroup group{core::make_uuid_v7(), "Group", false};
  group.asset_interface = !custom_mode_;
  for (int n = 2; std::ranges::any_of(groups_, [&](const auto& entry) { return entry.second.title == group.title; }); ++n)
    group.title = "Group " + std::to_string(n);
  layout_->add_group(std::move(group));
  sync_model(); show_settings();
}

void SetupInterfaceEditor::remove() {
  layout_->remove_selected();
  sync_model(); show_settings();
}

void SetupInterfaceEditor::show_settings() {
  const QSignalBlocker block(this);
  loading_ = true;
  const auto selected = layout_->selected_id();
  if (!selected) stack_->setCurrentIndex(0);
  else if (layout_->selected_group()) {
    const auto& group = groups_.at(selected->text());
    title_->setText(text(group.title));
    collapsed_->setChecked(group.collapsed);
    conditions_->set_group(group, controls());
    stack_->setCurrentIndex(2);
  } else {
    const auto& property = widgets_.at(selected->text()).property;
    mappings_->set_widget(widgets_.at(selected->text()), document_);
    mappings_->setVisible(!custom_mode_ && !widgets_.at(selected->text()).targets.empty());
    add_target_->setVisible(!custom_mode_ && property.type != core::CustomPropertyType::path);
    const bool numeric = property.type == core::CustomPropertyType::number;
    auto* form = static_cast<QFormLayout*>(stack_->widget(1)->layout());
    for (auto* field : {static_cast<QWidget*>(initial_->parentWidget()), static_cast<QWidget*>(minimum_->parentWidget()),
             static_cast<QWidget*>(maximum_->parentWidget()), static_cast<QWidget*>(step_->parentWidget()),
             static_cast<QWidget*>(decimals_->parentWidget())})
      form->setRowVisible(field, numeric);
    form->setRowVisible(clamps_, numeric);
    form->setRowVisible(flag_, property.type == core::CustomPropertyType::boolean);
    form->setRowVisible(options_, property.type == core::CustomPropertyType::choice);
    form->setRowVisible(choice_, property.type == core::CustomPropertyType::choice);
    form->setRowVisible(color_, property.type == core::CustomPropertyType::color);
    form->setRowVisible(path_, property.type == core::CustomPropertyType::path);
    if (property.type == core::CustomPropertyType::path) path_->set_property(property);
    QStringList options;
    for (const auto& option : property.options) options << text(option);
    options_->setPlainText(options.join('\n'));
    choice_->clear(); choice_->addItems(options);
    if (const auto* value = std::get_if<std::string>(&property.neutral)) choice_->setCurrentText(text(*value));
    if (const auto* value = std::get_if<core::Color>(&property.neutral)) {
      color_->setColor(*value); color_->setDefaultValue(*value);
    }
    label_->setText(text(property.name));
    description_->setText(text(property.description));
    if (numeric) {
      clamp_min_->setChecked(property.clamp_min);
      clamp_max_->setChecked(property.clamp_max);
      minimum_->setValue(property.minimum);
      maximum_->setValue(property.maximum);
      step_->setValue(property.step);
      decimals_->setValue(property.decimals);
      initial_->setRange(core::custom_property_minimum(property), core::custom_property_maximum(property));
      static_cast<ui::ScrubbableDoubleSpinBox*>(initial_)->setScrubRange(property.minimum, property.maximum);
      initial_->setDecimals(int(property.decimals));
      if (const auto* value = std::get_if<double>(&property.neutral)) initial_->setValue(*value);
    }
    if (const auto* value = std::get_if<bool>(&property.neutral)) flag_->setChecked(*value);
    QStringList drives;
    for (const auto& target : widgets_.at(selected->text()).targets) drives << target_text(target);
    drives_->setText(drives.isEmpty() ? QStringLiteral("Nothing") : drives.join(QLatin1Char('\n')));
    stack_->setCurrentIndex(1);
  }
  loading_ = false;
}

void SetupInterfaceEditor::store_settings() {
  const auto selected = layout_->selected_id();
  if (loading_ || !selected) return;
  if (layout_->selected_group()) {
    auto& group = groups_.at(selected->text());
    group.title = title_->text().trimmed().toStdString();
    group.collapsed = collapsed_->isChecked();
    conditions_->apply(group);
    layout_->update_group(group);
  } else {
    auto& property = widgets_.at(selected->text()).property;
    property.name = label_->text().trimmed().toStdString();
    property.description = description_->text().trimmed().toStdString();
    if (property.type == core::CustomPropertyType::number) {
      property.clamp_min = clamp_min_->isChecked();
      property.clamp_max = clamp_max_->isChecked();
      property.minimum = minimum_->value();
      property.maximum = maximum_->value();
      property.step = step_->value();
      property.decimals = decimals_->value();
      loading_ = true;
      initial_->setRange(core::custom_property_minimum(property), core::custom_property_maximum(property));
      static_cast<ui::ScrubbableDoubleSpinBox*>(initial_)->setScrubRange(property.minimum, property.maximum);
      initial_->setDecimals(int(property.decimals));
      loading_ = false;
      property.value = property.neutral = initial_->value();
    } else if (property.type == core::CustomPropertyType::boolean) {
      property.value = property.neutral = flag_->isChecked();
    } else if (property.type == core::CustomPropertyType::choice) {
      const auto previous_options = property.options;
      const auto previous = choice_->currentText();
      property.options.clear();
      QStringList options;
      for (const auto& line : options_->toPlainText().split('\n'))
        if (!line.trimmed().isEmpty()) { options << line.trimmed(); property.options.push_back(line.trimmed().toStdString()); }
      const QSignalBlocker block(choice_);
      choice_->clear(); choice_->addItems(options);
      if (options.contains(previous)) choice_->setCurrentText(previous);
      property.value = property.neutral = choice_->currentText().toStdString();
      if (previous_options != property.options) {
        mappings_->apply(widgets_.at(selected->text()));
        mappings_->set_widget(widgets_.at(selected->text()), document_);
      }
    } else if (property.type == core::CustomPropertyType::color) {
      property.value = property.neutral = color_->color();
    } else if (property.type == core::CustomPropertyType::path) {
      path_->apply(property);
    }
    mappings_->apply(widgets_.at(selected->text()));
    layout_->update_widget(widgets_.at(selected->text()));
  }
}

application::SetupInterface SetupInterfaceEditor::controls() const {
  return layout_->controls();
}

std::optional<QString> SetupInterfaceEditor::problem() const {
  try {
    if (!custom_mode_) application::validate_setup_interface(document_, controls());
    else {
      std::vector<core::CustomProperty> properties;
      for (const auto& widget : controls().widgets)
        if (!core::valid_custom_property(widget.property))
          return QStringLiteral("Check the control name, range, default and unique dropdown options.");
        else properties.push_back(widget.property);
      if (!core::valid_custom_property_layout(properties, controls().groups))
        return QStringLiteral("Check group conditions, unique control names and row layout.");
    }
  } catch (const std::invalid_argument& error) {
    return QString::fromUtf8(error.what());
  }
  return std::nullopt;
}
}  // namespace vecto::ui::windows
