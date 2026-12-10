#include "timeline_track_delegate.hpp"

namespace vecto::ui::windows {

TimelineTrackDelegate::TimelineTrackDelegate(QTreeWidget* tree)
  : QStyledItemDelegate(tree), tree_(tree) {}

QSize TimelineTrackDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const {
  auto size = QStyledItemDelegate::sizeHint(option, index);
  const auto height = index.data(kTimelineRowHeightRole);
  if (!index.data(kTimelineLayerRole).toString().isEmpty()) size.rwidth() += kTimelineLayerTogglesWidth;
  size.setHeight(height.isValid() ? height.toInt() : 24); return size;
}

QRect TimelineTrackDelegate::decorationRect(const QModelIndex& index, const QRect& rect) const {
  QStyleOptionViewItem option;
  option.initFrom(tree_); option.widget = tree_; option.rect = rect;
  option.decorationSize = tree_->iconSize();
  option.decorationAlignment = Qt::AlignCenter;
  initStyleOption(&option, index);
  return tree_->style()->subElementRect(QStyle::SE_ItemViewItemDecoration, &option, tree_);
}

}  // namespace vecto::ui::windows
