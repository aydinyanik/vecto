#pragma once

#include <QtWidgets/QStyledItemDelegate>
#include <QtWidgets/QTreeWidget>

namespace vecto::ui::windows {
// Item data overriding the 24 px row height (Drawing Layer rows); keys follow it.
inline constexpr int kTimelineRowHeightRole = Qt::UserRole + 8;
// The animation layer a row stands for; empty on every other row.
inline constexpr int kTimelineLayerRole = Qt::UserRole + 9;
// Room beside a layer row's name for its Mute and Solo toggles.
inline constexpr int kTimelineLayerToggleSize = 18;
inline constexpr int kTimelineLayerTogglesWidth = 2 * kTimelineLayerToggleSize + 7;
// Keep tree and key rows aligned without suppressing natural label widths:
// QTreeWidgetItem's fixed size hint would hide genuine horizontal overflow.
class TimelineTrackDelegate final : public QStyledItemDelegate {
 public:
  explicit TimelineTrackDelegate(QTreeWidget* tree);
  QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override;
  QRect decorationRect(const QModelIndex& index, const QRect& rect) const;
 private:
  QTreeWidget* tree_;
};
}  // namespace vecto::ui::windows
