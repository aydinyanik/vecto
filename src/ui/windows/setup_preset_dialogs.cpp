#include "setup_preset_dialogs.hpp"
#include "attribute_help.hpp"
#include "attribute_tooltips.hpp"
#include "menu_button.hpp"
#include "setup_interface_editor.hpp"
#include "vecto/core/appearance.hpp"
#include <QtGui/QAction>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QMenu>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QSplitter>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QTreeWidget>
#include <QtCore/QSignalBlocker>
#include <algorithm>
#include <initializer_list>
#include <stdexcept>
#include <string_view>

namespace vecto::ui::windows {
namespace {
constexpr int kNodeRole = Qt::UserRole + 1;
constexpr int kFxRole = Qt::UserRole + 2;
constexpr int kInputIdRole = Qt::UserRole + 3, kInputNameRole = Qt::UserRole + 4;
constexpr int kReferencedRole = Qt::UserRole + 5, kRequiredRole = Qt::UserRole + 6;
constexpr int kCollectionRole = Qt::UserRole + 7, kSavedRole = Qt::UserRole + 8;
enum Column { object_column, input_column, expose_column, kinds_column };
QMenu* input_kind_menu(QMenu& root, std::string_view kind) {
  // Match the creation toolbar's families, splitting its long primitives list
  // further so no submenu needs to span the height of the screen.
  struct Group { const char* path; std::initializer_list<std::string_view> kinds; };
  const Group groups[]{
      {"Objects/Primitives/Basic Shapes", {"rectangle", "circle", "arc", "pie", "polygon", "donut",
          "line", "arrow", "capsule", "trapezoid", "parallelogram", "background"}},
      {"Objects/Primitives/Symbols", {"star", "cross", "gear", "speech_bubble", "heart", "cloud",
          "crescent", "teardrop", "tetromino"}},
      {"Objects/Primitives/Curves and Patterns", {"spiral", "rose", "maurer_rose", "lissajous",
          "hypocycloid", "fractal_curve", "pattern_grid", "qr_code", "grid"}},
      {"Modifiers", {"deformer", "modifier", "mask"}},
      {"Generators", {"boolean", "blend", "point_generator"}},
      {"Effectors", {"effector"}},
      {"Fields", {"field"}},
      {"Objects/Physics", {"physics_constraint", "physics_force"}}};
  QString path = QStringLiteral("Objects");
  for (const auto& [category, kinds] : groups)
    if (std::ranges::find(kinds, kind) != kinds.end()) { path = QString::fromLatin1(category); break; }
  auto* menu = &root;
  for (const auto& title : path.split('/')) {
    QMenu* child = nullptr;
    for (auto* action : menu->actions())
      if (action->menu() && action->text() == title) { child = action->menu(); break; }
    if (!child) {
      child = menu->addMenu(title);
      child->setToolTipsVisible(true);
      child->menuAction()->setToolTip(attribute_tooltip(QStringLiteral("library.setup_preset.input_kinds")));
    }
    menu = child;
  }
  return menu;
}
QString fx_label(const QString& name, bool input) {
  return QStringLiteral("FX · ") + name + (input ? QStringLiteral(" (goes to your object)") : QString{});
}
void add_fx(QTreeWidgetItem& item, const core::Document& document, const core::Uuid& node, bool input) {
  const auto* appearance = document.appearance.appearance_of(node);
  if (!appearance) return;
  for (const auto& id : appearance->style_tags) {
    const auto* tag = document.appearance.find_style_tag(id);
    const auto* definition = tag ? document.appearance.find_style_definition(tag->definition) : nullptr;
    if (!definition) continue;
    auto* row = new QTreeWidgetItem(&item);
    const auto name = QString::fromUtf8(definition->name);
    row->setData(object_column, kFxRole, name);
    row->setText(object_column, fx_label(name, input));
    row->setFlags(Qt::ItemIsEnabled);
  }
}
void add_items(QTreeWidget& tree, QTreeWidgetItem* parent, const core::Document& document,
    const std::vector<core::Uuid>& nodes, const std::vector<core::Uuid>& checked, bool checkable,
    SetupInterfaceEditor* expose) {
  for (const auto& node : nodes) {
    auto* item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(&tree);
    const auto name = QString::fromUtf8(document.name_of(node));
    item->setText(object_column, name.isEmpty() ? QStringLiteral("Unnamed") : name);
    item->setData(object_column, kNodeRole, QString::fromStdString(node.text()));
    const bool input = checkable && std::ranges::find(checked, node) != checked.end();
    if (checkable) {
      item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
      item->setCheckState(input_column, input ? Qt::Checked : Qt::Unchecked);
    }
    if (expose) {
      auto* button = new QToolButton(&tree);
      button->setText(QStringLiteral("+"));
      button->setAutoRaise(true);
      button->setObjectName(QStringLiteral("AssetSetupExpose"));
      bind_attribute_help(button, QStringLiteral("library.setup_preset.expose"));
      QObject::connect(button, &QToolButton::clicked, button, [expose, node, button] { expose->pick(node, *button); });
      tree.setItemWidget(item, expose_column, button);
    }
    add_fx(*item, document, node, input);
    if (const auto* children = document.children_of(node))
      add_items(tree, item, document, *children, checked, checkable, expose);
  }
}
}  // namespace

QTreeWidget* add_setup_input_editor(QFormLayout& layout, QWidget& dialog, const core::Document& document,
    const std::vector<core::Uuid>& roots, const std::vector<core::Uuid>& checked, SetupInterfaceEditor* expose,
    const std::vector<application::SetupInput>& saved) {
  auto* tree = new QTreeWidget(&dialog);
  tree->setObjectName(QStringLiteral("AssetSetupInputs"));
  QStringList headers{QStringLiteral("Object"), QStringLiteral("Input")};
  headers << (expose ? QStringLiteral("Expose") : QString{}) << QStringLiteral("Accepts");
  tree->setHeaderLabels(headers);
  tree->header()->setStretchLastSection(false);
  // Keep names readable even when the input controls exceed the pane width.
  // A stretch section shrinks to almost nothing instead of allowing scrolling.
  tree->header()->setSectionResizeMode(object_column, QHeaderView::Interactive);
  tree->setColumnWidth(object_column, 240);
  tree->header()->setSectionResizeMode(input_column, QHeaderView::ResizeToContents);
  if (expose) tree->header()->setSectionResizeMode(expose_column, QHeaderView::ResizeToContents);
  tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
  tree->setMinimumHeight(160);
  tree->setMinimumWidth(360);
  bind_attribute_help(tree, QStringLiteral("library.setup_preset.inputs"));
  add_items(*tree, nullptr, document, roots, checked, true, expose);
  std::vector<core::Uuid> dependencies;
  try { dependencies = application::native_asset_dependencies(document, roots); } catch (const std::invalid_argument&) {}
  if (!dependencies.empty()) {
    // Referenced objects such as fields are saved too; they stay separate objects when applied.
    auto* group = new QTreeWidgetItem(tree);
    group->setText(object_column, QStringLiteral("Included dependencies"));
    group->setFlags(Qt::ItemIsEnabled);
    add_items(*tree, group, document, dependencies, {}, false, expose);
  }
  QObject::connect(tree, &QTreeWidget::itemChanged, tree, [](QTreeWidgetItem* item, int column) {
    if (column != input_column) return;
    const bool input = item->checkState(input_column) == Qt::Checked;
    for (int i = 0; i < item->childCount(); ++i)
      if (auto* child = item->child(i); child->data(object_column, kFxRole).isValid())
        child->setText(object_column, fx_label(child->data(object_column, kFxRole).toString(), input));
  });
  tree->header()->setSectionResizeMode(kinds_column, QHeaderView::ResizeToContents);
  for (QTreeWidgetItemIterator it(tree); *it; ++it) {
    auto* item = *it;
    if (!(item->flags() & Qt::ItemIsUserCheckable)) continue;
    auto* kinds = new MenuButton(tree);
    kinds->setObjectName(QStringLiteral("AssetSetupInputKinds"));
    kinds->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(kinds);
    menu->setToolTipsVisible(true);
    kinds->setMenu(menu);
    QStringList selected;
    const core::Uuid node{item->data(object_column, kNodeRole).toString().toStdString()};
    item->setData(object_column, kInputIdRole, QString::fromStdString(core::make_uuid_v7().text()));
    for (const auto& input : saved)
      if (std::ranges::find(input.defaults, node) != input.defaults.end()) {
        for (const auto& kind : input.accepted_kinds) selected << QString::fromStdString(kind);
        item->setData(object_column, kInputIdRole, QString::fromStdString(input.id.text()));
        item->setData(object_column, kInputNameRole, QString::fromStdString(input.name));
        item->setData(object_column, kReferencedRole, input.binding == application::SetupInputBinding::referenced);
        item->setData(object_column, kRequiredRole, input.required);
        item->setData(object_column, kCollectionRole, input.collection);
        item->setData(object_column, kSavedRole, true);
        break;
      }
    kinds->setProperty("inputIdentity", item->data(object_column, kInputIdRole));
    const auto update = [kinds, tree] {
      QStringList values, labels;
      for (const auto* action : kinds->menu()->findChildren<QAction*>())
        if (action->isCheckable() && action->isChecked()) { values << action->data().toString(); labels << action->text(); }
      for (auto* shared : tree->findChildren<QToolButton*>(QStringLiteral("AssetSetupInputKinds"))) {
        if (shared->property("inputIdentity") != kinds->property("inputIdentity")) continue;
        shared->setProperty("acceptedKinds", values);
        shared->setText(values.isEmpty() ? QStringLiteral("Any object") : labels.join(QStringLiteral(", ")));
        if (shared != kinds) for (auto* action : shared->menu()->findChildren<QAction*>()) if (action->isCheckable()) {
          const QSignalBlocker blocker(action); action->setChecked(values.contains(action->data().toString()));
        }
      }
    };
    auto* any = menu->addAction(QStringLiteral("Any object"));
    any->setToolTip(attribute_tooltip(QStringLiteral("library.setup_preset.input_kinds")));
    QObject::connect(any, &QAction::triggered, kinds, [kinds, update] {
      for (auto* action : kinds->menu()->findChildren<QAction*>()) if (action->isCheckable()) action->setChecked(false);
      update();
    });
    menu->addSeparator();
    for (const auto& kind : application::setup_input_kinds()) {
      const auto name = QString::fromStdString(kind);
      auto label = name; label.replace('_', ' '); if (!label.isEmpty()) label[0] = label[0].toUpper();
      auto* action = input_kind_menu(*menu, kind)->addAction(label);
      action->setToolTip(attribute_tooltip(QStringLiteral("library.setup_preset.input_kinds")));
      action->setData(name); action->setCheckable(true); action->setChecked(selected.contains(name));
      QObject::connect(action, &QAction::toggled, kinds, update);
    }
    update();
    bind_attribute_help(kinds, QStringLiteral("library.setup_preset.input_kinds"));
    kinds->setEnabled(item->checkState(input_column) == Qt::Checked);
    QObject::connect(tree, &QTreeWidget::itemChanged, kinds, [item, kinds](QTreeWidgetItem* changed, int column) {
      if (changed == item && column == input_column) kinds->setEnabled(item->checkState(input_column) == Qt::Checked);
    });
    tree->setItemWidget(item, kinds_column, kinds);
  }
  tree->expandAll();
  if (!expose) {
    layout.addRow(QStringLiteral("Setup inputs"), tree);
    return tree;
  }
  auto* columns = new QSplitter(Qt::Horizontal, &dialog);
  columns->setObjectName(QStringLiteral("AssetSetupColumns"));
  columns->setChildrenCollapsible(false);
  columns->addWidget(tree);
  columns->addWidget(expose->interface_pane());
  columns->addWidget(expose->settings_pane());
  columns->setMinimumHeight(400);
  columns->setSizes({460, 320, 260});
  columns->setStretchFactor(0, 1);
  columns->setStretchFactor(1, 1);
  layout.addRow(columns);
  return tree;
}

std::vector<application::SetupInput> setup_inputs(const QTreeWidget& tree) {
  std::vector<application::SetupInput> inputs;
  bool last_saved{};
  for (QTreeWidgetItemIterator it(const_cast<QTreeWidget*>(&tree)); *it; ++it) {
    if (!((*it)->flags() & Qt::ItemIsUserCheckable) || (*it)->checkState(input_column) != Qt::Checked) continue;
    application::SetupInput input;
    input.id = core::Uuid{(*it)->data(object_column, kInputIdRole).toString().toStdString()};
    input.name = ((*it)->data(object_column, kSavedRole).toBool()
        ? (*it)->data(object_column, kInputNameRole).toString() : (*it)->text(object_column)).toStdString();
    input.binding = (*it)->data(object_column, kReferencedRole).toBool() ? application::SetupInputBinding::referenced : application::SetupInputBinding::owned;
    input.required = (*it)->data(object_column, kRequiredRole).toBool();
    input.collection = (*it)->data(object_column, kCollectionRole).toBool();
    input.defaults = {core::Uuid((*it)->data(object_column, kNodeRole).toString().toStdString())};
    if (const auto* kinds = tree.itemWidget(*it, kinds_column))
      for (const auto& kind : kinds->property("acceptedKinds").toStringList()) input.accepted_kinds.push_back(kind.toStdString());
    const auto found = std::ranges::find(inputs, input.id, &application::SetupInput::id);
    if (found != inputs.end()) found->defaults.insert(found->defaults.end(), input.defaults.begin(), input.defaults.end());
    else { inputs.push_back(std::move(input)); last_saved = (*it)->data(object_column, kSavedRole).toBool(); }
  }
  if (!inputs.empty() && !last_saved) inputs.back().collection = true;
  return inputs;
}

std::vector<application::SetupInputAssignment> setup_assignments(
    const core::Document& document, const application::NativeAssetInfo& info, const std::vector<core::Uuid>& selection) {
  std::vector<application::SetupInputAssignment> assignments;
  if (info.inputs.empty()) return assignments;
  const auto roots = document.hierarchy_roots(selection);
  std::vector<core::Uuid> ordered;
  for (const auto& id : selection)
    if (std::ranges::find(roots, id) != roots.end()) ordered.push_back(id);
  for (std::size_t i = 0; i < ordered.size(); ++i) {
    const auto slot = std::min(i, info.inputs.size() - 1);
    if (slot == assignments.size()) assignments.push_back({info.inputs[slot].id, {}});
    assignments.back().objects.push_back(ordered[i]);
  }
  return assignments;
}
}  // namespace vecto::ui::windows
