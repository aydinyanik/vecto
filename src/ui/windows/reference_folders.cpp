#include "references_panel.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/reference_commands.hpp"
#include "reference_tree.hpp"
#include "../field_menu_command.hpp"
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QMenu>
#include <QtWidgets/QTreeWidgetItemIterator>
#include <array>

namespace vecto::ui::windows {
core::ReferenceOrganization ReferencesPanel::tree_organization() const {
  if (view_->currentIndex() != 0) return core::resolved_reference_organization(editor_.session.document(), rows_);
  core::ReferenceOrganization result; std::uint32_t order{};
  const auto collect = [&](const auto& self, QTreeWidgetItem* item, std::optional<core::Uuid> parent) -> void {
    if (item->data(0, kReferenceFolderRole).isValid()) {
      const core::Uuid id{item->data(0, kReferenceFolderRole).toString().toStdString()};
      result.folders.push_back({id, parent, item->text(0).toUtf8().toStdString(), item->data(0, kReferenceColorRole).toUInt(), order++});
      for (int i = 0; i < item->childCount(); ++i) self(self, item->child(i), id);
    } else if (item->data(0, Qt::UserRole).isValid()) {
      for (const auto& use : rows_[std::size_t(item->data(0, Qt::UserRole).toInt())].uses)
        result.placements.push_back({use, parent, order});
      ++order;
    }
  };
  for (int i = 0; i < tree_->topLevelItemCount(); ++i) collect(collect, tree_->topLevelItem(i), {});
  return result;
}
bool ReferencesPanel::organize(core::ReferenceOrganization value, const char* label) {
  const auto result = editor_.references.organize_references(std::move(value), label);
  force_rebuild_ = true;
  if (!result.ok) { message(QString::fromStdString(result.message)); rebuild(); return false; }
  refresh(); if (changed_) changed_(); return true;
}
QList<QTreeWidgetItem*> ReferencesPanel::selected_folders() const {
  QList<QTreeWidgetItem*> result;
  for (auto* item : tree_->selectedItems()) if (item->data(0, kReferenceFolderRole).isValid()) result.push_back(item);
  return result;
}
void ReferencesPanel::create_folder() {
  if (view_->currentIndex() != 0) view_->setCurrentIndex(0);
  auto value = tree_organization(); std::optional<core::Uuid> parent;
  auto* target = tree_->currentItem();
  while (target && !target->data(0, kReferenceFolderRole).isValid()) target = target->parent();
  if (target) parent = core::Uuid{target->data(0, kReferenceFolderRole).toString().toStdString()};
  std::uint32_t order{};
  for (const auto& item : value.folders) order = std::max(order, item.order + 1);
  for (const auto& item : value.placements) order = std::max(order, item.order + 1);
  std::string name = "New Folder";
  const auto used = [&](const std::string& candidate) { return std::ranges::any_of(value.folders, [&](const auto& item) { return item.parent == parent && item.name == candidate; }); };
  for (unsigned number = 2; used(name); ++number) name = "New Folder " + std::to_string(number);
  const auto id = core::make_uuid_v7(); value.folders.push_back({id, parent, name, 0xc99c55, order});
  if (!organize(std::move(value), "New Reference Folder")) return;
  QTimer::singleShot(0, this, [this, id] {
    for (QTreeWidgetItemIterator it(tree_); *it; ++it) if ((*it)->data(0, kReferenceFolderRole).toString().toStdString() == id.text()) {
      tree_->clearSelection(); tree_->setCurrentItem(*it); (*it)->setSelected(true);
      for (auto* parent = (*it)->parent(); parent; parent = parent->parent()) parent->setExpanded(true);
      tree_->scrollToItem(*it); tree_->editItem(*it, 0); break;
    }
  });
}
void ReferencesPanel::rename_folder(QTreeWidgetItem* item) {
  const auto name = item->text(0).trimmed();
  if (name.isEmpty()) { message("Folder names cannot be empty."); force_rebuild_ = true; return; }
  { const QSignalBlocker blocker(tree_); item->setText(0, name); }
  (void)organize(tree_organization(), "Rename Reference Folder");
}
void ReferencesPanel::color_folders(std::uint32_t color) {
  const auto selected = selected_folders(); if (selected.isEmpty()) return;
  auto value = tree_organization();
  for (auto& folder : value.folders) for (const auto* item : selected)
    if (folder.id.text() == item->data(0, kReferenceFolderRole).toString().toStdString()) folder.color = color;
  (void)organize(std::move(value), "Color Reference Folders");
}
bool ReferencesPanel::move_rows(const QList<QTreeWidgetItem*>& requested, QTreeWidgetItem* parent, int index) {
  if (view_->currentIndex() != 0 || requested.isEmpty() ||
      (parent && (parent->treeWidget() != tree_ || !parent->data(0, kReferenceFolderRole).isValid()))) return false;
  auto* destination = parent ? parent : tree_->invisibleRootItem();
  if (index < 0 || index > destination->childCount()) return false;
  QList<QTreeWidgetItem*> items;
  for (QTreeWidgetItemIterator it(tree_); *it; ++it) {
    if (!requested.contains(*it)) continue;
    auto* item = *it; bool nested{};
    if (!item->data(0, kReferenceFolderRole).isValid() &&
        (!item->data(0, Qt::UserRole).isValid() || item->data(0, Qt::UserRole + 1).toInt() != -1)) return false;
    for (auto* ancestor = item->parent(); ancestor; ancestor = ancestor->parent()) nested |= requested.contains(ancestor);
    for (auto* ancestor = parent; ancestor; ancestor = ancestor->parent()) if (ancestor == item) return false;
    if (!nested) items.push_back(item);
  }
  if (items.isEmpty()) return false;
  {
    const QSignalBlocker blocker(tree_);
    int removed_before{};
    for (auto* item : items) if (item->parent() == parent && destination->indexOfChild(item) < index) ++removed_before;
    index -= removed_before;
    for (auto* item : items) {
      auto* owner = item->parent() ? item->parent() : tree_->invisibleRootItem(); owner->takeChild(owner->indexOfChild(item));
    }
    destination->insertChildren(index, items);
    if (parent) parent->setExpanded(true);
  }
  return organize(tree_organization(), "Move References");
}
void ReferencesPanel::remove_folders() {
  auto folders = selected_folders(); if (folders.isEmpty()) return;
  // Unwrap deepest first; children keep their order and source links.
  std::ranges::sort(folders, [](const auto* a, const auto* b) { return a->data(0, kHierarchyDepthRole).toInt() > b->data(0, kHierarchyDepthRole).toInt(); });
  {
    const QSignalBlocker blocker(tree_);
    for (auto* folder : folders) {
      auto* parent = folder->parent() ? folder->parent() : tree_->invisibleRootItem();
      const auto index = parent->indexOfChild(folder); auto children = folder->takeChildren();
      parent->takeChild(index); parent->insertChildren(index, children); delete folder;
    }
  }
  (void)organize(tree_organization(), "Remove Reference Folders");
}
void ReferencesPanel::folder_menu(QMenu& menu) {
  const auto folders = selected_folders();
  const auto add = [&](const QString& text, bool enabled, std::function<void()> command) {
    auto* action = menu.addAction(text); action->setEnabled(enabled);
    connect(action, &QAction::triggered, this, [this, command = std::move(command)] { ui::run_field_menu_command(this, this, command); });
    return action;
  };
  add("New folder", true, [this] { create_folder(); })->setIcon(ui_icon(QStringLiteral("folder-filled"), {20, 20}, "#c99c55", devicePixelRatioF()));
  add("Rename folder", folders.size() == 1, [this] { const auto items = selected_folders(); if (items.size() == 1) tree_->editItem(items.front(), 0); });
  auto* colors = menu.addMenu("Folder color"); colors->setEnabled(!folders.isEmpty());
  const std::array<std::pair<const char*, std::uint32_t>, 9> palette{{{"Gold (default)", 0xc99c55}, {"Red", 0xe77979}, {"Orange", 0xea9a62},
      {"Yellow", 0xdccc6a}, {"Green", 0x83bf88}, {"Teal", 0x69bfc0}, {"Blue", 0x7aaaea}, {"Purple", 0xb493df}, {"Gray", 0xa5acb7}}};
  for (const auto& [name, color] : palette) {
    auto* action = colors->addAction(ui_icon(QStringLiteral("folder-filled"), {22, 22}, QColor::fromRgb(color).name().toLatin1(), devicePixelRatioF()), name);
    action->setData(color); action->setCheckable(true);
    action->setChecked(!folders.isEmpty() && std::ranges::all_of(folders, [&](const auto* item) { return item->data(0, kReferenceColorRole).toUInt() == color; }));
    connect(action, &QAction::triggered, this, [this, color] { ui::run_field_menu_command(this, this, [this, color] { color_folders(color); }); });
  }
  add("Remove folder (keep items)", !folders.isEmpty(), [this] { remove_folders(); });
  menu.addSeparator();
}
} // namespace vecto::ui::windows
