#include "references_panel.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "reference_tree.hpp"
#include "file_thumbnails.hpp"
#include <QtCore/QSignalBlocker>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QTreeWidgetItemIterator>
#include <array>
#include <map>

namespace vecto::ui::windows {
namespace {
constexpr int row_role = Qt::UserRole, use_role = Qt::UserRole + 1, key_role = Qt::UserRole + 2;
// One per core::ReferenceKind, in its order.
constexpr std::size_t kKinds = static_cast<std::size_t>(core::ReferenceKind::data) + 1;
const std::array<const char*, kKinds> categories{"3D / Alembic", "Images", "Image Sequences", "Video", "Audio", "Fonts",
                                                 "3D / glTF", "Data"};
const std::array<const char*, kKinds> badges{"3D", "IMG", "SEQ", "▶", "♪", "Aa", "glTF", "CSV"};
class OrderedItem final : public QTreeWidgetItem {
 public:
  using QTreeWidgetItem::QTreeWidgetItem;
  bool operator<(const QTreeWidgetItem& other) const override {
    return data(0, kReferenceOrderRole).toUInt() < other.data(0, kReferenceOrderRole).toUInt();
  }
};
QString owner_name(const core::Document& document, const core::ReferenceUse& use) {
  const auto name = document.name_of(use.owner);
  return QString::fromUtf8(name.data(), qsizetype(name.size()));
}
}
void ReferencesPanel::rebuild() {
  thumbnail_document_ = std::make_shared<const core::Document>(editor_.session.document()); thumbnails_->cancel_pending();
  saved_organization_ = editor_.session.document().reference_organization();
  organization_ = core::resolved_reference_organization(editor_.session.document(), rows_);
  std::set<QString> selected, expanded, seen;
  const auto current = tree_->currentItem() ? tree_->currentItem()->data(0, key_role).toString() : QString{};
  for (QTreeWidgetItemIterator it(tree_); *it; ++it) {
    const auto key = (*it)->data(0, key_role).toString(); seen.insert(key);
    if ((*it)->isExpanded()) expanded.insert(key);
    if ((*it)->isSelected()) selected.insert(key);
  }
  updating_ = true; const QSignalBlocker blocker(tree_); tree_->clear();
  const bool organized = view_->currentIndex() == 0; tree_->setOrganized(organized);
  std::map<std::string, QTreeWidgetItem*> folders;
  if (organized) {
    for (const auto& folder : organization_.folders) {
      auto* item = new OrderedItem(QStringList{QString::fromStdString(folder.name)});
      item->setData(0, kReferenceFolderRole, QString::fromStdString(folder.id.text()));
      item->setData(0, key_role, "folder\n" + QString::fromStdString(folder.id.text()));
      item->setData(0, kReferenceColorRole, folder.color); item->setData(0, kReferenceOrderRole, folder.order);
      item->setData(0, kHierarchyStyledRole, true);
      item->setIcon(0, ui_icon(QStringLiteral("folder-filled"), {24, 24}, QColor::fromRgb(folder.color).name().toLatin1(), devicePixelRatioF()));
      item->setFlags(item->flags() | Qt::ItemIsEditable); item->setToolTip(0, "Drag items into this folder · F2 to rename");
      folders.emplace(folder.id.text(), item);
    }
    for (const auto& folder : organization_.folders) {
      auto* item = folders.at(folder.id.text());
      if (folder.parent) folders.at(folder.parent->text())->addChild(item); else tree_->addTopLevelItem(item);
    }
  }
  std::array<QTreeWidgetItem*, kKinds> groups{}; std::size_t placement{};
  for (std::size_t i = 0; i < rows_.size(); ++i) {
    const auto& row = rows_[i]; const auto type = static_cast<std::size_t>(row.kind);
    const auto& location = organization_.placements.at(placement); placement += row.uses.size();
    QTreeWidgetItem* parent = organized && location.folder ? folders.at(location.folder->text()) : nullptr;
    if (!organized) {
      if (!groups[type]) {
        auto* group = new OrderedItem(tree_, {categories[type]}); groups[type] = group;
        group->setData(0, key_role, QString("type:%1").arg(type)); group->setData(0, kReferenceOrderRole, unsigned(type));
        group->setFlags(Qt::ItemIsEnabled); group->setExpanded(true);
      }
      parent = groups[type];
    }
    const auto stored = core::stored_reference_path(row.locator, row.relative_path, document_path_);
    const auto mode = row.locator.empty() ? "System" : row.mixed_path_mode ? "Mixed" : row.relative_path ? "Relative" : "Absolute";
    auto* item = new OrderedItem(QStringList{QString::fromStdString(row.name), "Loading", QString::number(row.uses.size()), mode, QString::fromStdString(stored)});
    if (parent) parent->addChild(item); else tree_->addTopLevelItem(item);
    item->setData(0, row_role, int(i)); item->setData(0, use_role, -1); item->setData(0, key_role, QString::fromStdString(row.key));
    item->setData(0, kReferenceOrderRole, organized ? location.order : unsigned(i)); item->setData(0, kHierarchyStyledRole, true);
    item->setData(0, Qt::UserRole + 4, badges[type]);
    item->setToolTip(0, "Click the thumbnail to preview · " + QString::fromStdString(row.name));
    item->setToolTip(4, "Resolved: " + QString::fromStdString(row.locator));
    item->setFlags((item->flags() | Qt::ItemIsEditable) & ~Qt::ItemIsDropEnabled);
    for (std::size_t j = 0; j < row.uses.size(); ++j) {
      const auto& use = row.uses[j]; const auto path = core::reference_path_edit(editor_.session.document(), use);
      auto* child = new QTreeWidgetItem(item, {owner_name(editor_.session.document(), use), {}, {}, path.locator.empty() ? "System" : path.relative_path ? "Relative" : "Absolute",
          QString::fromStdString(core::stored_reference_path(path.locator, path.relative_path, document_path_))});
      child->setData(0, row_role, int(i)); child->setData(0, use_role, int(j));
      child->setData(0, Qt::UserRole + 3, QString::fromStdString(use.owner.text()));
      child->setData(0, key_role, QString::fromStdString(row.key + '\n' + use.owner.text()));
      child->setToolTip(0, QString::fromStdString(use.owner.text()));
      child->setFlags((child->flags() | Qt::ItemIsEditable) & ~(Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled));
      if (row.kind == core::ReferenceKind::data) child->setText(0, QStringLiteral("Data Source"));
    }
    if (row.kind == core::ReferenceKind::data) add_data_readers(item, row);
  }
  tree_->invisibleRootItem()->sortChildren(0, Qt::AscendingOrder);
  const auto restore = [&](const auto& self, QTreeWidgetItem* item, int depth) -> void {
    item->setData(0, kHierarchyDepthRole, depth);
    const auto key = item->data(0, key_role).toString();
    if (key == current) tree_->setCurrentItem(item, 0, QItemSelectionModel::NoUpdate);
    item->setSelected(selected.contains(key));
    if (item->data(0, kReferenceFolderRole).isValid()) {
      item->setExpanded(expanded.contains(key) || !seen.contains(key)); item->sortChildren(0, Qt::AscendingOrder);
    } else if (item->data(0, row_role).isValid()) item->setExpanded(expanded.contains(key));
    for (int j = 0; j < item->childCount(); ++j) self(self, item->child(j), depth + 1);
  };
  for (int i = 0; i < tree_->topLevelItemCount(); ++i) restore(restore, tree_->topLevelItem(i), 0);
  updating_ = false; update_health(); filter(); update_selection();
}
void ReferencesPanel::filter() {
  const auto query = search_->text().trimmed(); const auto type = types_->currentData().toInt(), state = states_->currentData().toInt();
  const auto visit = [&](const auto& self, QTreeWidgetItem* item, QString parents) -> bool {
    bool visible{};
    if (item->data(0, row_role).isValid()) {
      const auto& row = rows_[std::size_t(item->data(0, row_role).toInt())];
      const auto found = health_.find(row.key); const auto health = found == health_.end() ? ReferenceState::loading : found->second.state;
      auto text = parents + '\n' + QString::fromStdString(row.name + '\n' + row.locator); bool selected{};
      for (const auto& use : row.uses) {
        text += '\n' + owner_name(editor_.session.document(), use);
        selected |= std::ranges::find(editor_.session.selection().ordered, use.owner) != editor_.session.selection().ordered.end();
      }
      visible = (type < 0 || type == int(row.kind)) &&
          (state == -1 || (state == -2 && health != ReferenceState::available && health != ReferenceState::loading) || state == int(health)) &&
          (!selection_only_->isChecked() || selected) && (query.isEmpty() || text.contains(query, Qt::CaseInsensitive));
    } else {
      parents += '\n' + item->text(0);
      for (int j = 0; j < item->childCount(); ++j) visible |= self(self, item->child(j), parents);
      if (item->data(0, kReferenceFolderRole).isValid() && type < 0 && state == -1 && !selection_only_->isChecked())
        visible |= query.isEmpty() || parents.contains(query, Qt::CaseInsensitive);
    }
    item->setHidden(!visible); return visible;
  };
  for (int i = 0; i < tree_->topLevelItemCount(); ++i) visit(visit, tree_->topLevelItem(i), {});
  update_selection();
}
} // namespace vecto::ui::windows
