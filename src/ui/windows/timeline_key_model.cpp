#include "timeline_key_model.hpp"

#include <QtCore/QStringList>
#include <algorithm>
#include <utility>

namespace vecto::ui::windows {

int TimelineKeyModel::rowCount(const QModelIndex& parent) const {
  return parent.isValid() ? 0 : static_cast<int>(rows_.size());
}

int TimelineKeyModel::columnCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : columns_; }

const TimelineKeyCell* TimelineKeyModel::cell(int row, int column) const {
  const auto& cells = row_at(row).cells;
  const auto found = std::ranges::lower_bound(cells, column, {}, &TimelineKeyCell::column);
  return found != cells.end() && found->column == column ? &*found : nullptr;
}

// Object rows outnumber the model's rows while the dope sheet is not shown.
const TimelineKeyModel::Row& TimelineKeyModel::row_at(int row) const {
  static const Row empty;
  return row >= 0 && row < static_cast<int>(rows_.size()) ? rows_[static_cast<std::size_t>(row)] : empty;
}

const std::vector<TimelineKeyCell>& TimelineKeyModel::cells(int row) const { return row_at(row).cells; }

QColor TimelineKeyModel::color(int row) const { return row_at(row).color; }

const core::Uuid& TimelineKeyModel::track(int row) const { return row_at(row).track; }

QVariant TimelineKeyModel::data(const QModelIndex& index, int role) const {
  const auto* key = index.isValid() ? cell(index.row(), index.column()) : nullptr;
  if (!key) return {};
  switch (role) {
    case kKeyframeIdsRole: {
      QStringList ids;
      for (const auto& id : key->keys) ids.push_back(QString::fromStdString(id.text()));
      return ids;
    }
    case kKeyframeFrameRole: return key->frame;
    case kKeyframeIncomingRole: return static_cast<int>(key->marker.incoming);
    case kKeyframeOutgoingRole: return static_cast<int>(key->marker.outgoing);
    case kKeyframeColorRole: return color(index.row());
    case Qt::UserRole: return QString::fromStdString(track(index.row()).text());
    case Qt::UserRole + 1: return QString::fromStdString(key->keys.front().text());
    case Qt::TextAlignmentRole: return static_cast<int>(Qt::AlignCenter);
    case Qt::AccessibleTextRole:
      return key->keys.size() > 1 ? QStringLiteral("%1 keys in frame cell").arg(key->keys.size())
                                  : QStringLiteral("Keyframe %1").arg(key->frame);
    default: return {};
  }
}

QVariant TimelineKeyModel::headerData(int section, Qt::Orientation orientation, int role) const {
  if (orientation != Qt::Horizontal || role != Qt::DisplayRole)
    return QAbstractTableModel::headerData(section, orientation, role);
  const auto frame = static_cast<std::int64_t>(first_frame_) + section;
  return frame % 5 == 0 ? QString::number(frame) : QString{};
}

Qt::ItemFlags TimelineKeyModel::flags(const QModelIndex& index) const {
  return index.isValid() ? Qt::ItemIsSelectable | Qt::ItemIsEnabled : Qt::NoItemFlags;
}

void TimelineKeyModel::setRowCount(int rows) {
  const int current = static_cast<int>(rows_.size());
  rows = std::max(0, rows);
  if (rows > current) {
    beginInsertRows({}, current, rows - 1);
    rows_.resize(static_cast<std::size_t>(rows));
    endInsertRows();
  } else if (rows < current) {
    beginRemoveRows({}, rows, current - 1);
    rows_.resize(static_cast<std::size_t>(rows));
    endRemoveRows();
  }
}

void TimelineKeyModel::setColumnCount(int columns) {
  columns = std::max(0, columns);
  if (columns > columns_) {
    beginInsertColumns({}, columns_, columns - 1);
    columns_ = columns;
    endInsertColumns();
  } else if (columns < columns_) {
    beginRemoveColumns({}, columns, columns_ - 1);
    columns_ = columns;
    for (auto& row : rows_)
      std::erase_if(row.cells, [columns](const TimelineKeyCell& cell) { return cell.column >= columns; });
    endRemoveColumns();
  }
}

void TimelineKeyModel::setFirstFrame(std::int32_t frame) {
  if (frame == first_frame_) return;
  first_frame_ = frame;
  if (columns_ > 0) emit headerDataChanged(Qt::Horizontal, 0, columns_ - 1);
}

void TimelineKeyModel::clearContents() {
  beginResetModel();
  for (auto& row : rows_) row = {};
  endResetModel();
}

void TimelineKeyModel::setRowKeys(int row, const core::Uuid& track, QColor color, std::vector<TimelineKeyCell> cells) {
  if (row < 0 || row >= static_cast<int>(rows_.size())) return;
  auto& target = rows_[static_cast<std::size_t>(row)];
  target.track = track;
  target.color = color;
  target.cells = std::move(cells);
  if (columns_ > 0) emit dataChanged(index(row, 0), index(row, columns_ - 1));
}

}  // namespace vecto::ui::windows
