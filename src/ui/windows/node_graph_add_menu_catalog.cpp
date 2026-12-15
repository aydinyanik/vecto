#include "node_graph_add_menu_catalog.hpp"

#include "attribute_tooltips.hpp"

#include "vecto/core/modifier_menu_catalog.hpp"

#include <QAction>
#include <QMenu>

#include <algorithm>
#include <array>

namespace vecto::ui::windows {
namespace {
QString text(std::string_view value) {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

// Graph-only list nodes feed the Cloner, so they follow the shared catalog's Cloning group.
constexpr std::array<std::string_view, 2> kClonerListNodes{"field_list", "effector_list"};

std::size_t cloner_list_order(std::string_view key) {
  const auto found = std::ranges::find(kClonerListNodes, key);
  return found == kClonerListNodes.end() ? 0 : core::kModifierMenuEntries.size() + static_cast<std::size_t>(found - kClonerListNodes.begin());
}

std::size_t group_index(std::string_view id) {
  for (std::size_t i = 0; i < core::kModifierMenuGroups.size(); ++i)
    if (core::kModifierMenuGroups[i].id == id) return i;
  return core::kModifierMenuGroups.size();
}
}  // namespace

NodeGraphAddMenuCatalog::NodeGraphAddMenuCatalog(QMenu& geometry) {
  modifiers_ = geometry.addMenu("Modifiers"); modifiers_->setObjectName("nodeGraphModifiers");
  generators_ = geometry.addMenu("Generators"); generators_->setObjectName("nodeGraphGenerators");
  geometry.addSeparator();
  for (const auto& group : core::kModifierMenuGroups) {
    auto title = text(group.title);
    auto* parent = group.section == core::ModifierMenuSection::modifiers ? modifiers_ : generators_;
    auto* menu = parent->addMenu(title.replace(u'&', QStringLiteral("&&")));
    menu->setObjectName("nodeGraphModifierGroup_" + text(group.id)); menu->setToolTipsVisible(true);
    groups_.push_back(menu);
  }
  other_ = modifiers_->addMenu("Other"); other_->setObjectName("nodeGraphModifierGroup_other"); other_->setToolTipsVisible(true);
  placed_.resize(groups_.size());
}

QMenu* NodeGraphAddMenuCatalog::menu_for(std::string_view key, bool modifier_node) {
  if (cloner_list_order(key)) return groups_[group_index(core::kModifierMenuEntries[core::modifier_menu_entry_index("cloner")].group)];
  const auto index = core::modifier_menu_entry_index(key);
  if (index == core::kModifierMenuEntries.size()) return modifier_node ? other_ : nullptr;
  const auto group = core::kModifierMenuEntries[index].group;
  for (std::size_t i = 0; i < core::kModifierMenuGroups.size(); ++i)
    if (core::kModifierMenuGroups[i].id == group) return groups_[i];
  return other_;
}

void NodeGraphAddMenuCatalog::place(std::string_view key, QAction* action) {
  if (const auto order = cloner_list_order(key)) {
    placed_[group_index(core::kModifierMenuEntries[core::modifier_menu_entry_index("cloner")].group)].push_back({order, action});
    return;
  }
  const auto index = core::modifier_menu_entry_index(key);
  if (index == core::kModifierMenuEntries.size()) {
    other_placed_.push_back({other_placed_.size(), action});
    return;
  }
  const auto group = core::kModifierMenuEntries[index].group;
  for (std::size_t i = 0; i < core::kModifierMenuGroups.size(); ++i)
    if (core::kModifierMenuGroups[i].id == group) placed_[i].push_back({index, action});
}

QString NodeGraphAddMenuCatalog::hint(std::string_view key) {
  if (key == "expand_stroke")
    return QStringLiteral("Converts each curve's stroke (width, caps, joins) into filled outline geometry.");
  if (key == "modifier.generate.path-outline")
    return QStringLiteral("Builds a filled band of a set width around each contour (inside, centered or outside); no stroke caps.");
  if (key == "field_list")
    return QStringLiteral("Stacks Fields as ordered layers with their own blend, strength and space; outputs one Field.");
  if (key == "effector_list")
    return QStringLiteral("Collects ordered Effectors, each with its own Field input; connect it to a Cloner's Effectors input.");
  if (key == "anchor_info" || key == "shape_info" || key == "geometry_proximity" ||
      key == "points_in_radius" || key == "geometry_raycast" || key == "connect_neighbors" ||
      key == "random_value" || key == "velocity" || key.starts_with("shader_") ||
      key == "data_table" || key == "text_to_choice")
    return attribute_action_tooltip(QStringLiteral("NodeGraphAddNode.") + text(key));
  if (key == "automata")
    return QStringLiteral("Clones its source and keeps cellular state across frames; drive an Effector List with an Automata Data Field to show the cell state.");
  return {};
}

void NodeGraphAddMenuCatalog::finish() {
  for (std::size_t i = 0; i < groups_.size(); ++i) {
    auto& placed = placed_[i];
    std::ranges::sort(placed, {}, &Placed::order);
    for (const auto& item : placed) groups_[i]->removeAction(item.action);
    for (std::size_t j = 0; j < placed.size(); ++j) {
      if (j && placed[j].order < core::kModifierMenuEntries.size() && core::kModifierMenuEntries[placed[j].order].separator_before) groups_[i]->addSeparator();
      groups_[i]->addAction(placed[j].action);
    }
    groups_[i]->menuAction()->setVisible(!placed.empty());
  }
  if (!other_placed_.empty()) modifiers_->insertSeparator(other_->menuAction());
  other_->menuAction()->setVisible(!other_placed_.empty());
  for (auto* section : {modifiers_, generators_})
    section->menuAction()->setVisible(std::ranges::any_of(section->actions(), [](const QAction* action) { return action->isVisible() && !action->isSeparator(); }));
}

}  // namespace vecto::ui::windows
