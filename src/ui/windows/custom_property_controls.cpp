#include "custom_property_controls.hpp"
#include "vecto/core/timeline_commands.hpp"

#include "collapsible_attribute_section.hpp"
#include "product_dialog.hpp"
#include "setup_interface_editor.hpp"
#include "setup_path_controls.hpp"
#include "component_animation_controls.hpp"
#include "interface_control_row.hpp"
#include "menu_button.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "../field_menu_command.hpp"
#include <QtWidgets/QSplitter>
#include "../numeric_field_factory.hpp"
#include "vecto/core/custom_property.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QStringList>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {

core::PropertyType presented_type(core::CustomPropertyType type) {
  switch (type) {
    case core::CustomPropertyType::number: return core::PropertyType::number;
    case core::CustomPropertyType::boolean: return core::PropertyType::boolean;
    case core::CustomPropertyType::choice: return core::PropertyType::string;
    case core::CustomPropertyType::path: return core::PropertyType::string;
    case core::CustomPropertyType::color: return core::PropertyType::color;
  }
  return core::PropertyType::number;
}

std::optional<core::PropertyValue> presented(const core::AnimationValue& value) {
  if (const auto* number = std::get_if<double>(&value)) return *number;
  if (const auto* flag = std::get_if<bool>(&value)) return *flag;
  if (const auto* text = std::get_if<std::string>(&value)) return *text;
  if (const auto* color = std::get_if<core::Color>(&value)) return *color;
  return std::nullopt;
}

const core::CustomProperty* primary_property(const core::EditorServices& editor, std::string_view address) {
  const auto id = core::custom_property_id(address);
  const auto& selection = editor.session.inspected_selection();
  if (!id || selection.ordered.empty()) return nullptr;
  return editor.session.displayed_document().custom_properties.find(
      selection.primary.value_or(selection.ordered.front()), *id);
}

}  // namespace

CustomPropertyControls::CustomPropertyControls(core::EditorServices& editor, std::function<void()> changed,
                                               std::function<void(QString)> failed, QWidget* parent, bool asset_interface)
    : QWidget(parent), editor_(editor), asset_interface_(asset_interface), changed_(std::move(changed)), failed_(std::move(failed)),
      rows_{editor_, refresh_, gesture_,
            {.number_row = QStringLiteral("CustomField_"), .number_field = QStringLiteral("Custom_"),
             .check = QStringLiteral("Custom_"), .choice = QStringLiteral("Custom_"), .label = {},
             .stream = "Edit Custom Property", .color = "Edit Custom Property Color", .edit = "Edit Custom Property",
             .reset = "Reset Custom Property"},
            // Reset returns a property to its Neutral.
            [this](std::string_view id) -> std::optional<core::PropertyValue> {
              const auto* property = primary_property(editor_, id);
              return property ? presented(property->neutral) : std::nullopt;
            },
            [this] { changed_(); }, [this] { changed_(); },
            [this](QString message) { failed_(std::move(message)); },
            {.definition = [this](std::string_view id) { return definition(id); }}} {
  setObjectName(QStringLiteral("CustomPropertyControls"));
  auto* outer = new QVBoxLayout(this);
  outer->setContentsMargins(0, 12, 0, 0);
  outer->setSpacing(4);
  body_ = new QWidget(this);
  column_ = new QVBoxLayout(body_);
  column_->setContentsMargins(0, 0, 0, 0);
  column_->setSpacing(0);

  auto* buttons = new QWidget(this);
  auto* row = new QHBoxLayout(buttons);
  row->setContentsMargins(4, 0, 4, 0);
  add_ = new MenuButton(buttons);
  add_->setObjectName(QStringLiteral("CustomPropertyAdd"));
  add_->setText(QStringLiteral("Add Control…"));
  add_->setPopupMode(QToolButton::InstantPopup);
  bind_attribute_help(add_, QStringLiteral("library.setup_preset.add_control"));
  auto* menu = new QMenu(add_);
  menu->setToolTipsVisible(true);
  for (const auto& [type, label] : {std::pair{core::CustomPropertyType::number, QStringLiteral("Number")},
                                    std::pair{core::CustomPropertyType::boolean, QStringLiteral("Checkbox")},
                                    std::pair{core::CustomPropertyType::choice, QStringLiteral("Dropdown")},
                                    std::pair{core::CustomPropertyType::color, QStringLiteral("Color")},
                                    std::pair{core::CustomPropertyType::path, QStringLiteral("Path")}})
    {
      auto* action = menu->addAction(label);
      action->setToolTip(attribute_tooltip(QStringLiteral("library.setup_preset.add_") +
        QString::fromUtf8(core::custom_property_type_name(type).data(), qsizetype(core::custom_property_type_name(type).size()))));
      connect(action, &QAction::triggered, this, [this, type] {
        ui::run_field_menu_command(add_, this, [this, type] { edit_properties(type); });
      });
    }
  add_->setMenu(menu);
  edit_ = new QPushButton(QStringLiteral("Edit Interface…"), buttons);
  edit_->setObjectName(QStringLiteral("CustomPropertyEdit"));
  bind_attribute_help(edit_, QStringLiteral("library.setup_preset.edit_custom"));
  connect(edit_, &QPushButton::clicked, this, [this] { edit_properties(); });
  row->addWidget(add_);
  row->addWidget(edit_);
  row->addStretch(1);
  outer->addWidget(buttons);
  buttons->setVisible(!asset_interface_);
  outer->addWidget(body_);
  outer->addStretch(1);
}

const core::PropertyDefinition* CustomPropertyControls::definition(std::string_view id) const {
  const auto found = std::ranges::find(definitions_, id, &core::PropertyDefinition::id);
  return found == definitions_.end() ? nullptr : &*found;
}

void CustomPropertyControls::refresh() {
  if (gesture_ && editor_.session.transaction_active()) return;
  gesture_.release();
  auto properties = editor_.properties.common_custom_properties();
  std::erase_if(properties, [this](const auto& property) { return property.asset_interface != asset_interface_; });
  const auto& selection = editor_.session.inspected_selection().ordered;
  const auto& shown = editor_.session.displayed_document();
  const auto& authored = editor_.session.document();
  std::vector<core::PropertyDescriptor> descriptors;
  std::vector<std::string> structure;
  for (const auto& property : properties) {
    const auto address = core::custom_property_address(property);
    core::PropertyDescriptor descriptor{address, property.name, presented_type(property.type), selection.size(),
                                        selection.size()};
    std::optional<core::PropertyValue> first;
    for (std::size_t i = 0; i < selection.size(); ++i) {
      const auto* value = shown.custom_properties.find(selection[i], property.id);
      auto current = value ? presented(value->value) : std::nullopt;
      if (i == 0) first = std::move(current);
      else if (current != first) descriptor.mixed = true;
    }
    if (!descriptor.mixed) descriptor.common_value = std::move(first);
    descriptor.animatable = property.type != core::CustomPropertyType::path;
    descriptor.keyed = std::size_t(std::ranges::count_if(selection, [&](const core::Uuid& owner) {
      return authored.find_container_animation_track(owner, address) != nullptr;
    }));
    descriptors.push_back(std::move(descriptor));
    // Definition changes rebuild the rows; values only refresh them.
    std::string key = address + '|' + property.name + '|' + std::to_string(property.minimum) + '|' +
                      std::to_string(property.maximum) + '|' + std::to_string(property.step) + '|' +
                      std::to_string(property.decimals);
    for (const auto& option : property.options) key += '|' + option;
    key += '|' + (property.group ? property.group->text() : std::string{}) + '|' + property.description + '|' + (property.row ? property.row->text() : std::string{});
    key += property.clamp_min ? "|clamp-min" : "|free-min";
    key += property.clamp_max ? "|clamp-max" : "|free-max";
    if (property.type == core::CustomPropertyType::path) {
      key += '|' + std::get<std::string>(property.neutral);
      for (const auto& target : property.media_targets) key += '|' + target.text();
    }
    structure.push_back(std::move(key));
  }
  const auto& owner_selection = editor_.session.inspected_selection();
  const auto* record = owner_selection.ordered.empty() ? nullptr
      : authored.custom_properties.of(owner_selection.primary.value_or(owner_selection.ordered.front()));
  auto groups = record ? record->groups : std::vector<core::CustomPropertyGroup>{};
  if (asset_interface_ && record) for (const auto& preset : record->presets) {
    structure.push_back("preset|" + preset.id.text());
    for (const auto& slot : preset.inputs) {
      structure.push_back(slot.id.text() + '|' + slot.name);
      for (const auto& id : slot.objects) structure.push_back(id.text() + '|' + std::string(authored.name_of(id)));
    }
  }
  std::erase_if(groups, [this](const auto& group) { return group.asset_interface != asset_interface_; });
  for (const auto& group : groups) {
    if ((!editor_.timeline.playing() && !gesture_) || !group_visibility_.contains(group.id)) {
      group_visibility_[group.id] = std::ranges::all_of(selection, [&](const auto& owner) {
        const auto* values = shown.custom_properties.of(owner);
        return values && core::custom_property_group_visible(group, values->properties);
      });
    }
    structure.push_back(group.id.text() + '|' + group.title + '|' + (group.collapsed ? "1" : "0"));
    if (const auto section = group_sections_.find(group.id); section != group_sections_.end())
      section->second->setVisible(group_visibility_[group.id]);
  }
  edit_->setEnabled(!selection.empty());
  add_->setEnabled(!selection.empty());
  if (refresh_.update(editor_, descriptors, structure, true)) {
    InspectorRefresh::refresh_animation(body_);
    return;
  }
  group_sections_.clear();
  std::erase_if(group_visibility_, [&](const auto& entry) {
    return std::ranges::none_of(groups, [&](const auto& group) { return group.id == entry.first; });
  });
  while (column_->count() > 0) {
    auto* item = column_->takeAt(0);
    if (auto* widget = item->widget()) { widget->hide(); widget->deleteLater(); }
    delete item;
  }
  texts_.clear();
  definitions_.clear();
  for (const auto& property : properties) {
    const auto& id = texts_.emplace_back(core::custom_property_address(property));
    const auto& label = texts_.emplace_back(property.name);
    core::PropertyDefinition presentation{id, label, presented_type(property.type)};
    presentation.tooltip = texts_.emplace_back(property.description);
    presentation.minimum = core::custom_property_minimum(property);
    presentation.maximum = core::custom_property_maximum(property);
    presentation.step = property.step > 0 ? property.step : 0.01;
    presentation.decimals = int(std::lround(property.decimals));
    presentation.section = asset_interface_ ? "Asset" : "Custom";
    for (std::size_t i = 0; i < property.options.size(); ++i)
      presentation.options.push_back({std::int64_t(i), property.options[i], property.options[i]});
    definitions_.push_back(std::move(presentation));
  }
  // Ungrouped runs share a form; each group is a collapsible section in first-use order.
  QFormLayout* loose = nullptr;
  std::vector<std::pair<core::Uuid, QFormLayout*>> sections;
  const auto make_form = [](QWidget* parent) {
    auto* form = new QFormLayout(parent);
    form->setContentsMargins(4, 4, 4, 4);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    return form;
  };
  const auto& descriptors_shown = refresh_.properties();
  for (std::size_t i = 0; i < descriptors_shown.size() && i < properties.size(); ++i) {
    const auto& property = properties[i];
    const auto group = property.group ? std::ranges::find(groups, *property.group, &core::CustomPropertyGroup::id)
                                      : groups.end();
    QFormLayout* form = nullptr;
    if (group == groups.end()) {
      if (!loose) {
        auto* holder = new QWidget(body_);
        loose = make_form(holder);
        column_->addWidget(holder);
      }
      form = loose;
    } else if (const auto open = std::ranges::find(sections, group->id, &std::pair<core::Uuid, QFormLayout*>::first);
               open != sections.end()) {
      form = open->second;
    } else {
      auto* content = new QWidget;
      form = make_form(content);
      auto* section = new CollapsibleAttributeSection(QString::fromStdString(group->title), content, body_);
      section->setDefaultExpanded(!group->collapsed);
      section->setExpanded(!group->collapsed);
      section->setVisible(group_visibility_[group->id]);
      group_sections_[group->id] = section;
      column_->addWidget(section);
      sections.emplace_back(group->id, form);
      loose = nullptr;
    }
    const auto add_row = [&](QFormLayout& target, std::size_t index) {
      const int row = target.rowCount();
      if (properties[index].type == core::CustomPropertyType::path) {
        auto* control = make_setup_path_control(editor_, properties[index], descriptors_shown[index].mixed,
            changed_, failed_, target.parentWidget());
        target.addRow(authored_property_label(editor_, descriptors_shown[index].id,
            QString::fromStdString(properties[index].name), control, target.parentWidget(), false, changed_, failed_), control);
        const auto address = descriptors_shown[index].id;
        refresh_.bind(address, [this, control, address] {
          if (const auto* descriptor = refresh_.property(address)) refresh_setup_path_control(control, *descriptor);
        });
        return;
      }
      rows_.add_row(target, descriptors_shown[index]);
      if (properties[index].type == core::CustomPropertyType::number) {
        const auto field_name = QStringLiteral("Custom_") + QString::fromStdString(descriptors_shown[index].id);
        if (auto* editor = dynamic_cast<ui::ScrubbableDoubleSpinBox*>(target.parentWidget()->findChild<QDoubleSpinBox*>(field_name)))
          editor->setScrubRange(properties[index].minimum, properties[index].maximum);
      }
      if (!properties[index].description.empty())
        for (const auto role : {QFormLayout::LabelRole, QFormLayout::FieldRole})
          if (auto* item = target.itemAt(row, role); item && item->widget())
            item->widget()->setToolTip(QString::fromStdString(properties[index].description));
    };
    if (property.row && i + 1 < properties.size() && properties[i + 1].row == property.row &&
        properties[i + 1].group == property.group) {
      auto* left = new QWidget;
      auto* right = new QWidget;
      add_row(*make_form(left), i);
      add_row(*make_form(right), i + 1);
      form->addRow(new InterfaceControlRow(left, right, body_));
      ++i;
    } else add_row(*form, i);
  }
  body_->setVisible(!properties.empty());
}

void CustomPropertyControls::edit_properties(std::optional<core::CustomPropertyType> add) {
  const auto& selection = editor_.session.inspected_selection();
  if (selection.ordered.empty()) return;
  application::SetupInterface initial;
  for (auto property : editor_.properties.common_custom_properties())
    if (property.asset_interface == asset_interface_) initial.widgets.push_back({std::move(property), {}});
  const auto* record = editor_.session.document().custom_properties.of(
      selection.primary.value_or(selection.ordered.front()));
  if (record) for (const auto& group : record->groups)
    if (group.asset_interface == asset_interface_) initial.groups.push_back(group);
  ProductDialog dialog(window(), QStringLiteral("Edit Custom Interface"), QString{}, DialogTone::info);
  dialog.set_compact_editor();
  dialog.setObjectName(QStringLiteral("CustomInterfaceDialog"));
  SetupInterfaceEditor interface(editor_.session.document(), std::move(initial), dialog, true, &editor_);
  if (add) interface.add_control(*add);
  auto* split = new QSplitter(Qt::Horizontal, &dialog);
  split->addWidget(interface.interface_pane());
  split->addWidget(interface.settings_pane());
  split->setChildrenCollapsible(false);
  split->setMinimumHeight(320);
  split->setMinimumWidth(600);
  split->setSizes({460, 300});
  dialog.add_body(split);
  dialog.resize(800, 440);
  auto* error = dialog.add_detail(QString{});
  error->hide();
  auto* cancel = dialog.add_cancel_button();
  bind_attribute_help(cancel, QStringLiteral("library.setup_preset.cancel_custom"));
  auto* apply = dialog.add_button(QStringLiteral("Apply"), 1, ProductDialog::ButtonRole::primary);
  // Validation stays in the editor so invalid input can be corrected without losing the draft.
  disconnect(apply, nullptr, &dialog, nullptr);
  bind_attribute_help(apply, QStringLiteral("library.setup_preset.apply_custom"));
  connect(apply, &QPushButton::clicked, &dialog, [&] {
    if (const auto problem = interface.problem()) { error->setText(*problem); error->show(); return; }
    const auto result = interface.controls();
    std::vector<core::CustomProperty> properties;
    for (const auto& widget : result.widgets) properties.push_back(widget.property);
    const auto outcome = editor_.properties.replace_custom_interface(properties, result.groups, asset_interface_);
    if (!outcome.ok) { error->setText(QString::fromStdString(outcome.message)); error->show(); return; }
    dialog.done(1);
  });
  dialog.set_default_button(apply);
  if (dialog.exec() == 1) changed_();
}

}  // namespace vecto::ui::windows
