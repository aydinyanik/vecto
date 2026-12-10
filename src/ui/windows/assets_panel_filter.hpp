#pragma once

#include "vecto/application/asset_query.hpp"
#include "file_thumbnails.hpp"
#include <QtCore/QHash>
#include <QtCore/QSet>
#include <QtCore/QSortFilterProxyModel>
#include <algorithm>

namespace vecto::ui::windows::asset_panel_detail {
enum Role { FileRole = Qt::UserRole + 1, ResourceRole, IdentityRole, CollectionRole, SearchRole,
            FavoriteRole, KindRole, FolderRole, AvailableRole, VariantRole, GroupRole, VariantCountRole,
            CategoryRole, TagRole, NameRole, InspectionRole, InspectionPendingRole, ProviderRole, WordSearchRole };

inline std::string folded(const QString& value) { return value.toCaseFolded().toStdString(); }
inline std::vector<std::string> folded(const QStringList& values) {
  std::vector<std::string> result;
  for (const auto& value : values) result.push_back(folded(value));
  return result;
}

// Keep the source rows intact: placement, drag and per-variant user metadata always
// address the exact selected artwork. Only the browser projects one tile per icon.
class AssetFilter final : public QSortFilterProxyModel {
 public:
  explicit AssetFilter(QObject* parent) : QSortFilterProxyModel(parent) {}
  void configure(application::AssetQuery query, bool relevance) {
    query_ = std::move(query);
    relevance_ = relevance;
    rebuild();
  }
  void choose(const QModelIndex& source) {
    preferred_[source.data(GroupRole).toString()] = source.data(IdentityRole).toString();
    rebuild();
  }
  [[nodiscard]] QModelIndexList variants(const QModelIndex& index) const {
    QModelIndexList result;
    const auto found = groups_.constFind(index.data(GroupRole).toString());
    if (found == groups_.cend()) return result;
    for (const int row : *found) {
      const auto candidate = sourceModel()->index(row, 0);
      if (matches(candidate)) result.push_back(candidate);
    }
    std::ranges::sort(result, [](const auto& a, const auto& b) {
      return a.data(VariantRole).toString() < b.data(VariantRole).toString();
    });
    return result;
  }
  QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override {
    if (role == VariantCountRole) {
      const auto group = QSortFilterProxyModel::data(index, GroupRole).toString();
      const auto found = groups_.constFind(group);
      return found == groups_.cend() ? 1 : static_cast<int>(found->size());
    }
    if (role == Qt::ToolTipRole) {
      auto text = QSortFilterProxyModel::data(index, role).toString();
      const int count = data(index, VariantCountRole).toInt();
      if (count > 1) text += QString("\n%1 variants · Choose the selected icon's style below the grid").arg(count);
      const auto inspected = QSortFilterProxyModel::data(index, InspectionRole);
      if (inspected.isValid()) {
        const auto result = inspected.value<FilePreview>();
        if (!result.error.isEmpty()) text += '\n' + result.error;
        if (result.palette.recolorable) text += "\nRecolorable / Any Color";
      } else if (QSortFilterProxyModel::data(index, InspectionPendingRole).toBool()) text += "\nIndexing preview and palette…";
      return text;
    }
    return QSortFilterProxyModel::data(index, role);
  }

 protected:
  bool filterAcceptsRow(int row, const QModelIndex& parent) const override {
    return !parent.isValid() && visible_.contains(row);
  }
  bool lessThan(const QModelIndex& a, const QModelIndex& b) const override {
    if (relevance_ && scores_.value(a.row()) != scores_.value(b.row()))
      return scores_.value(a.row()) < scores_.value(b.row());
    const int compared = QString::compare(a.data().toString(), b.data().toString(), Qt::CaseInsensitive);
    return compared ? compared < 0 : a.data(IdentityRole).toString() < b.data(IdentityRole).toString();
  }

 private:
  bool matches(const QModelIndex& index) const {
    return scores_.value(index.row(), -1) >= 0;
  }
  int rank(const QModelIndex& index) const {
    if (preferred_.value(index.data(GroupRole).toString()) == index.data(IdentityRole).toString()) return -1;
    const auto style = index.data(VariantRole).toString();
    return (style.contains("Outline") || style.contains("Regular") ? 0 : 2) + (style.startsWith("24") ? 0 : 1);
  }
  void rebuild() {
    groups_.clear(); visible_.clear(); scores_.clear();
    QHash<QString, int> chosen;
    QHash<QString, int> group_scores;
    for (int row = 0; row < sourceModel()->rowCount(); ++row) {
      const auto index = sourceModel()->index(row, 0);
      const auto inspected = index.data(InspectionRole);
      const auto preview = inspected.value<FilePreview>();
      const application::AssetQueryRecord record{
          folded(index.data(NameRole).toString()), folded(index.data(SearchRole).toString()),
          folded(index.data(WordSearchRole).toString()),
          index.data(FolderRole).toString().toStdString(), folded(index.data(CollectionRole).toString()),
          folded(index.data(VariantRole).toString()), folded(index.data(CategoryRole).toStringList()),
          folded(index.data(TagRole).toStringList()), index.data(KindRole).toInt(), index.data(FavoriteRole).toBool(),
          inspected.isValid() && preview.state == FilePreview::State::ready ? &preview.palette : nullptr};
      scores_[row] = application::asset_query_score(query_, record).value_or(-1);
      const auto group = index.data(GroupRole).toString();
      if (group.isEmpty()) { if (matches(index)) visible_.insert(row); continue; }
      groups_[group].push_back(row);
      if (!matches(index)) continue;
      const auto score = scores_.value(row);
      group_scores[group] = std::min(group_scores.value(group, score), score);
      const auto previous = chosen.constFind(group);
      if (previous == chosen.cend() || rank(index) < rank(sourceModel()->index(*previous, 0))) chosen[group] = row;
    }
    for (auto it = chosen.cbegin(); it != chosen.cend(); ++it) {
      visible_.insert(it.value());
      scores_[it.value()] = group_scores.value(it.key());
    }
    for (auto it = preferred_.begin(); it != preferred_.end();) {
      if (!groups_.contains(it.key())) it = preferred_.erase(it); else ++it;
    }
    invalidate();
  }
  application::AssetQuery query_;
  QHash<QString, QList<int>> groups_;
  QHash<QString, QString> preferred_;
  QSet<int> visible_;
  QHash<int, int> scores_;
  bool relevance_{true};
};
}  // namespace vecto::ui::windows::asset_panel_detail
