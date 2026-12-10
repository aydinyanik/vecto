#include "rig_bone_tree_delegate.hpp"

#include <QtGui/QIcon>
#include <QtGui/QPainter>
#include <QtGui/QPen>
#include <QtWidgets/QApplication>
#include <QtWidgets/QStyle>

#include <algorithm>

namespace vecto_desktop {
namespace {
constexpr int kIndent = 14;      // one tree level
constexpr int kSideMargin = 6;   // around the row's content
constexpr int kIconGap = 6;      // between swatch and name
constexpr int kIconSize = 12;

QStyle* row_style(const QStyleOptionViewItem& option) {
  return option.widget ? option.widget->style() : QApplication::style();
}
}  // namespace

void RigBoneTreeDelegate::paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
  QStyleOptionViewItem item(option);
  initStyleOption(&item, index);
  const auto icon = item.icon;
  const auto text = item.text;
  // The row's background and highlight, from the active theme.
  item.text.clear();
  item.icon = QIcon();
  item.features &= ~(QStyleOptionViewItem::HasDisplay | QStyleOptionViewItem::HasDecoration);
  auto* style = row_style(option);
  style->drawControl(QStyle::CE_ItemViewItem, &item, painter, option.widget);

  const auto depth = index.data(kDepthRole).toInt();
  const auto last = index.data(kLastRole).toBool();
  const auto continuing = index.data(kContinuingRole).toUInt();
  const auto selected = option.state.testFlag(QStyle::State_Selected);
  const auto role = selected ? QPalette::HighlightedText : QPalette::Text;
  const auto group = option.state.testFlag(QStyle::State_Enabled) ? QPalette::Active : QPalette::Disabled;
  const auto ink = option.palette.color(group, role);

  const QRect& row = option.rect;
  const auto line_x = [&](int level) { return row.left() + kSideMargin + level * kIndent + kIndent / 2; };
  const int middle = row.center().y();
  painter->save();
  auto line_color = ink;
  line_color.setAlphaF(0.45F);
  painter->setPen(QPen(line_color, 1));
  for (int level = 0; level + 1 < depth; ++level)
    if (level < 32 && (continuing >> level) & 1U) painter->drawLine(line_x(level), row.top(), line_x(level), row.bottom());
  if (depth > 0) {
    // The connector: |- for a Bone with later siblings, an elbow for the last one.
    const int x = line_x(depth - 1);
    painter->drawLine(x, row.top(), x, last ? middle : row.bottom());
    painter->drawLine(x, middle, x + kIndent / 2 + 2, middle);
  }
  painter->restore();

  const int content = row.left() + kSideMargin + depth * kIndent;
  const QRect swatch(content, middle - kIconSize / 2, kIconSize, kIconSize);
  icon.paint(painter, swatch);
  const QRect label(swatch.right() + 1 + kIconGap, row.top(), std::max(0, row.right() - swatch.right() - kIconGap - kSideMargin),
                    row.height());
  style->drawItemText(painter, label, Qt::AlignVCenter | Qt::AlignLeft, option.palette, option.state.testFlag(QStyle::State_Enabled),
                      option.fontMetrics.elidedText(text, Qt::ElideRight, label.width()), role);
}

QSize RigBoneTreeDelegate::sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const {
  auto size = QStyledItemDelegate::sizeHint(option, index);
  const auto text_width = option.fontMetrics.horizontalAdvance(index.data(Qt::DisplayRole).toString());
  size.setWidth(2 * kSideMargin + index.data(kDepthRole).toInt() * kIndent + kIconSize + kIconGap + text_width);
  return size;
}
}  // namespace vecto_desktop
