#include "hierarchy_model.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "selection_set_reference_ui.hpp"
#include "object_reference_picker.hpp"
#include "vecto/application/setup_package.hpp"

#include <QtCore/QMimeData>
#include <algorithm>
#include <QtCore/QStringList>


namespace vecto::ui::windows {

namespace {

using Kind = HierarchyRowKind;

bool is_owner_row(const HierarchyRow& row) { return hierarchy_owner_kind(row.key.kind); }

}  // namespace

void HierarchyRowValues::set(int role, QVariant value) {
  for (auto& [stored_role, stored] : roles)
    if (stored_role == role) { stored = std::move(value); return; }
  roles.emplace_back(role, std::move(value));
}

QVariant HierarchyRowValues::value(int role) const {
  for (const auto& [stored_role, stored] : roles)
    if (stored_role == role) return stored;
  return {};
}

HierarchyModel::HierarchyModel(const core::EditorServices& editor, QObject* parent)
  : QAbstractItemModel(parent), editor_(editor), root_(std::make_unique<HierarchyRow>()) {}

HierarchyModel::~HierarchyModel() = default;

bool HierarchyModel::set_package_scope(std::optional<core::Uuid> owner) {
  if (owner && !application::setup_package(editor_.session.document(), *owner)) return false;
  if (package_scope_ == owner) return true;
  package_scope_ = std::move(owner);
  package_session_ = editor_.session.document_session_generation();
  rebuild();
  return true;
}

std::vector<HierarchyRowKey> HierarchyModel::child_keys(const HierarchyRow& parent) const {
  if (&parent == root_.get() && package_scope_) {
    HierarchyRow boundary;
    boundary.parent = root_.get();
    boundary.key.kind = Kind::object; boundary.key.id = *package_scope_;
    return hierarchy_child_keys(editor_, boundary);
  }
  if (parent.key.kind == Kind::object && application::setup_package(editor_.session.document(), parent.key.id)) return {};
  return hierarchy_child_keys(editor_, parent);
}

HierarchyRow* HierarchyModel::row_of(const QModelIndex& index) const {
  return index.isValid() ? static_cast<HierarchyRow*>(index.internalPointer()) : root_.get();
}

QModelIndex HierarchyModel::index_of(const HierarchyRow& row) const {
  return row.parent ? createIndex(row.row, 0, &row) : QModelIndex{};
}

QModelIndex HierarchyModel::index(int row, int column, const QModelIndex& parent) const {
  const auto* owner = row_of(parent);
  if (column != 0 || row < 0 || row >= static_cast<int>(owner->children.size())) return {};
  return createIndex(row, 0, owner->children[static_cast<std::size_t>(row)].get());
}

QModelIndex HierarchyModel::parent(const QModelIndex& child) const {
  if (!child.isValid()) return {};
  return index_of(*row_of(child)->parent);
}

int HierarchyModel::rowCount(const QModelIndex& parent) const {
  if (parent.column() > 0) return 0;
  return static_cast<int>(row_of(parent)->children.size());
}

int HierarchyModel::columnCount(const QModelIndex&) const { return 1; }

QModelIndex HierarchyModel::rowIndex(const core::Uuid& id) const {
  const auto found = rows_by_id_.find(id);
  return found == rows_by_id_.end() ? QModelIndex{} : index_of(*found->second);
}

const HierarchyRowKey* HierarchyModel::rowKey(const QModelIndex& index) const {
  return index.isValid() ? &row_of(index)->key : nullptr;
}

const HierarchyRowValues& HierarchyModel::values_of(const HierarchyRow& row) const {
  if (!row.values || row.generation != generation_) {
    row.values = hierarchy_row_values(editor_, row);
    row.generation = generation_;
    if (row.values->shared) shared_rows_.insert(&row);
  }
  return *row.values;
}

QString HierarchyModel::style_key(const HierarchyRow& row) const {
  if (row.key.kind == Kind::node_graph)
    return hierarchy_node_rows_key(QString::fromStdString(row.key.owner.text()));
  return row.key.style.empty() ? QString{} : QString::fromStdString(row.key.style.text());
}

bool HierarchyModel::tag_hidden(const HierarchyRow& row) const {
  return row.parent && row.parent->key.kind == Kind::object && !tags_.collapsed.isEmpty() &&
      tags_.collapsed.contains(style_key(row));
}

bool HierarchyModel::view_hidden(const HierarchyRow& row) const {
  return hidden_ ? hidden_(row.row, index_of(*row.parent)) : tag_hidden(row);
}

bool HierarchyModel::tagRowHidden(const QModelIndex& index) const {
  return index.isValid() && tag_hidden(*row_of(index));
}

bool HierarchyModel::initiallyExpanded(const QModelIndex& index) const {
  if (!index.isValid()) return false;
  const auto& row = *row_of(index);
  switch (row.key.kind) {
  case Kind::artboard:
  case Kind::object:
  case Kind::audio_fx_tag:
    return true;
  case Kind::style_tag:
    return !tags_.collapsed.contains(style_key(row));
  case Kind::appearance_effect:
    return !row.children.empty();
  default:
    return false;
  }
}

int HierarchyModel::depth(const HierarchyRow& row) const {
  int depth = -1;
  for (const auto* cursor = &row; cursor->parent; cursor = cursor->parent) ++depth;
  return depth;
}

bool HierarchyModel::has_visible_child(const HierarchyRow& row) const {
  return std::ranges::any_of(row.children, [&](const auto& child) { return !view_hidden(*child); });
}

bool HierarchyModel::has_next_visible(const HierarchyRow& row) const {
  const auto& siblings = row.parent->children;
  for (auto index = static_cast<std::size_t>(row.row) + 1; index < siblings.size(); ++index)
    if (siblings[index]->key.kind != Kind::particle_actions &&
        siblings[index]->key.kind != Kind::particle_emitter && !view_hidden(*siblings[index])) return true;
  return false;
}

QVariant HierarchyModel::data(const QModelIndex& index, int role) const {
  if (!index.isValid()) return {};
  const auto& row = *row_of(index);
  const auto id = [&] { return QString::fromStdString(row.key.id.text()); };
  switch (role) {
  case kHierarchyDepthRole:
    return depth(row);
  case kHierarchyHasChildrenRole:
    return has_visible_child(row);
  case kHierarchyHasNextSiblingRole:
    return has_next_visible(row);
  case kHierarchyAncestorLinesRole: {
    // One byte per ancestor level from the top: whether it continues below.
    QByteArray lines(depth(row), '\0');
    int level = lines.size() - 1;
    for (const auto* ancestor = row.parent; ancestor && ancestor->parent && level >= 0;
         ancestor = ancestor->parent, --level)
      lines[level] = has_next_visible(*ancestor) ? '\1' : '\0';
    return lines;
  }
  case kHierarchyExpandedRole:
    return expanded_ && expanded_(index);
  case kHierarchyDragSourceRole:
    return row.drag_source;
  case kHierarchyFocusedTagRole:
    return static_cast<int>(is_owner_row(row) && id() == tags_.owner ? tags_.tag : HierarchyTagFocus::none);
  case kHierarchyFocusedStyleRole:
    return is_owner_row(row) && id() == tags_.owner ? tags_.style : QString{};
  case kHierarchyFocusedGraphRole:
    return is_owner_row(row) && id() == tags_.graph_owner ? tags_.graph : QString{};
  case kHierarchyExpandedStylesRole: {
    if (row.key.kind != Kind::object) return {};
    QStringList expanded;
    for (const auto& style : values_of(row).value(kHierarchyStyleTagsRole).toStringList())
      if (!tags_.collapsed.contains(style)) expanded.push_back(style);
    const auto nodes = hierarchy_node_rows_key(id());
    if (!values_of(row).value(kHierarchyGraphsRole).toStringList().isEmpty() &&
        !tags_.collapsed.contains(nodes))
      expanded.push_back(nodes);
    return expanded;
  }
  case Qt::EditRole:
    role = Qt::DisplayRole;
    break;
  default:
    break;
  }
  if (row.key.kind == Kind::object && (role == kHierarchyWarningRole || role == Qt::ToolTipRole)) {
    if (const auto text = defect_text(row.key.id); !text.isEmpty()) {
      if (role == kHierarchyWarningRole) return true;
      const auto tooltip = values_of(row).value(role).toString();
      return tooltip.isEmpty() ? text : tooltip + QLatin1Char(0x0A) + text;
    }
  }
  auto value = values_of(row).value(role);
  if ((role == Qt::DisplayRole || role == kHierarchyNameRole) && warning_ && warning_->owner &&
      row.key.kind == Kind::object && row.key.id == *warning_->owner)
    value = value.toString() +
        (warning_->stale_cache ? QStringLiteral("  ⚠ stale") : QStringLiteral("  ⚠"));
  return value;
}

bool HierarchyModel::setData(const QModelIndex& index, const QVariant& value, int role) {
  if (!index.isValid() || role != kHierarchyDragSourceRole) return false;
  auto& row = *row_of(index);
  if (row.drag_source == value.toBool()) return true;
  row.drag_source = value.toBool();
  emit dataChanged(index, index, {role});
  return true;
}

Qt::ItemFlags HierarchyModel::flags(const QModelIndex& index) const {
  if (!index.isValid()) return Qt::ItemIsDropEnabled;
  // A row's flags follow from its key and its target's existence; sync() removes rows whose
  // target disappeared. Reuse them across generations: QTreeView reads every row's flags on
  // each layout, which otherwise recomputed all rows' display values after every edit.
  const auto& row = *row_of(index);
  return row.values ? row.values->flags : values_of(row).flags;
}

QMimeData* HierarchyModel::mimeData(const QModelIndexList& indexes) const {
  auto* mime = QAbstractItemModel::mimeData(indexes);
  if (mime) {
    QByteArray boards;
    for (const auto& row : indexes)
      if (row.data(Qt::UserRole + 1).toString() == QStringLiteral("artboard"))
        boards += row.data(Qt::UserRole).toString().toUtf8() + '\n';
    if (!boards.isEmpty()) mime->setData(kArtboardsMime, boards);
  }
  // Several object rows: all of them, for lists that take objects (a binding's Bones).
  if (mime && indexes.size() > 1) {
    QByteArray ids;
    for (const auto& row : indexes) {
      const auto kind = row.data(Qt::UserRole + 1).toString();
      const auto id = row.data(Qt::UserRole).toString();
      if (id.isEmpty() || kind == QStringLiteral("artboard") || kind.contains(QStringLiteral("tag")) ||
          kind.startsWith(QStringLiteral("appearance-")))
        continue;
      ids += id.toUtf8() + '\n';
    }
    if (!ids.isEmpty()) mime->setData(kObjectReferencesMime, ids);
  }
  if (!mime || indexes.size() != 1 || !indexes.front().isValid()) return mime;
  if (const auto id = indexes.front().data(Qt::UserRole).toString(); !id.isEmpty())
    mime->setData(kObjectReferencesMime, id.toUtf8());
  const auto& row = indexes.front();
  const auto kind = row.data(Qt::UserRole + 1).toString();
  if (const auto ref = selection_set_from_index(row)) {
    mime->setData(kSelectionSetReferenceMime, selection_set_mime_data(*ref));
    if (kind != QStringLiteral("point-selection-tag")) return mime;
  }
  if (kind == QStringLiteral("attachment-tag")) {
    mime->setData("application/x-vecto-attachment-role", row.data(Qt::UserRole + 3).toString().toUtf8());
    return mime;
  }
  // An FX row names its effect and the object row it sits under (node editor drops).
  if (kind == QStringLiteral("appearance-effect")) {
    auto owner = row.parent();
    while (owner.isValid() && !owner.data(kHierarchyStyledRole).toBool()) owner = owner.parent();
    if (owner.isValid())
      mime->setData(kEffectReferenceMime, row.data(Qt::UserRole).toString().toUtf8() + '\n' +
          owner.data(Qt::UserRole).toString().toUtf8() + '\n' + QByteArray::fromStdString(editor_.session.document().id().text()));
  }
  if (kind == QStringLiteral("artboard") || kind == QStringLiteral("style-tag") ||
      kind.startsWith(QStringLiteral("appearance-")) || kind.startsWith(QStringLiteral("audio-fx-"))) return mime;
  if (kind == QStringLiteral("point-selection-tag")) {
    const auto owner = row.data(Qt::UserRole + 2).toString();
    const auto tag = row.data(Qt::UserRole).toString();
    mime->setData("application/x-vecto-point-tag-reference", (owner + "|" + tag).toUtf8());
    return mime;
  }
  const auto id = row.data(Qt::UserRole).toString();
  if (!id.isEmpty()) mime->setData(kObjectReferenceMime, id.toUtf8());
  return mime;
}

Qt::DropActions HierarchyModel::supportedDragActions() const { return Qt::CopyAction | Qt::MoveAction; }

Qt::DropActions HierarchyModel::supportedDropActions() const { return Qt::CopyAction | Qt::MoveAction; }

void HierarchyModel::setTagState(HierarchyTagState state) {
  QSet<QString> owners{tags_.owner, state.owner, tags_.graph_owner, state.graph_owner};
  for (const auto& key : (tags_.collapsed - state.collapsed) + (state.collapsed - tags_.collapsed)) {
    if (key.startsWith(QStringLiteral("nodes:"))) owners.insert(key.mid(6));
    else if (const auto* tag = editor_.session.document().appearance.find_style_tag(core::Uuid{key.toStdString()}))
      owners.insert(QString::fromStdString(tag->owner.text()));
  }
  tags_ = std::move(state);
  for (const auto& owner : owners) {
    if (owner.isEmpty()) continue;
    const auto index = rowIndex(core::Uuid{owner.toStdString()});
    if (index.isValid()) emit dataChanged(index, index);
  }
}

void HierarchyModel::setWarning(std::optional<core::EvaluationWarning> warning) {
  const auto same = [](const auto& a, const auto& b) {
    return a.has_value() == b.has_value() &&
        (!a || (a->owner == b->owner && a->detail == b->detail && a->stale_cache == b->stale_cache));
  };
  if (same(warning_, warning)) return;
  const auto changed = [this](const std::optional<core::EvaluationWarning>& value) {
    if (!value || !value->owner) return;
    const auto index = rowIndex(*value->owner);
    if (index.isValid()) emit dataChanged(index, index, {Qt::DisplayRole, kHierarchyNameRole});
  };
  const auto previous = std::exchange(warning_, std::move(warning));
  changed(previous);
  changed(warning_);
}

void HierarchyModel::setImageDefects(std::vector<core::ImageDefects> defects) {
  std::erase_if(defects, [](const auto& value) { return value.repaired; });
  if (defects == defects_) return;
  std::vector<core::Uuid> owners;
  for (const auto& value : defects_) owners.push_back(value.owner);
  for (const auto& value : defects) owners.push_back(value.owner);
  defects_ = std::move(defects);
  for (const auto& owner : owners) {
    const auto index = rowIndex(owner);
    if (index.isValid()) emit dataChanged(index, index, {kHierarchyWarningRole, Qt::ToolTipRole});
  }
}

QString HierarchyModel::defect_text(const core::Uuid& owner) const {
  const auto found = std::ranges::find(defects_, owner, &core::ImageDefects::owner);
  if (found == defects_.end() || found->frames.empty()) return {};
  const auto* image = editor_.session.document().raster.find_image(owner);
  const auto repair = QStringLiteral("FX > Blur & Sharpen > NaN Cleanup repairs them.");
  if (!image || !image->video) return QStringLiteral("NaN/Inf pixels in this image (render-engine defects). ") + repair;
  constexpr std::size_t kListed = 8;
  QStringList numbers;
  for (std::size_t i = 0; i < found->frames.size() && i < kListed; ++i) numbers << QString::number(found->frames[i].first);
  if (found->frames.size() > kListed) numbers << QStringLiteral("… %1 more").arg(found->frames.size() - kListed);
  return QStringLiteral("NaN/Inf pixels on frames %1 (render-engine defects). ").arg(numbers.join(QStringLiteral(", "))) + repair;
}

}  // namespace vecto::ui::windows
