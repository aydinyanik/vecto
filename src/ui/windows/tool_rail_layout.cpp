#include "tool_rail_layout.hpp"

#include "attribute_help.hpp"
#include "ui_icons.hpp"

#include <QtCore/QEvent>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QStyle>
#include <QtWidgets/QWidget>
#include <algorithm>

namespace vecto::ui::windows {

namespace {

constexpr int kPageButtonHeight = 16;
// Keeps the down button off the covered strip's edge, like the gap below the
// other bottom tools.
constexpr int kPageButtonBottomMargin = 4;
constexpr int kToolPitch = 40;

QPushButton* make_page_button(QWidget* rail, const QString& name, QStringView icon,
                              const QString& label) {
  auto* button = new QPushButton(rail);
  button->setObjectName(name);
  button->setProperty("railPager", true);
  button->setFocusPolicy(Qt::NoFocus);
  button->setAutoRepeat(true);
  set_icon_button(button, icon, label, {14, 14}, true);
  bind_attribute_help(button, name);
  button->hide();
  return button;
}

bool is_page_button(const QWidget* widget) {
  return widget->property("railPager").toBool();
}

}  // namespace

ToolRailLayout::ToolRailLayout(QWidget* rail) : QObject(rail), rail_(rail) {
  rail_->installEventFilter(this);
  page_up_ = make_page_button(rail_, QStringLiteral("ToolRailPageUp"), u"chevron-up",
                              QStringLiteral("Show tools above"));
  page_down_ = make_page_button(rail_, QStringLiteral("ToolRailPageDown"), u"chevron-down",
                                QStringLiteral("Show tools below"));
  QObject::connect(page_up_, &QPushButton::clicked, this, [this] { pageBy(-1); });
  QObject::connect(page_down_, &QPushButton::clicked, this, [this] { pageBy(1); });
}

void ToolRailLayout::pageBy(int direction) {
  const int target = std::clamp(scroll_ + direction * page_step_, 0, max_scroll_);
  if (target == scroll_) return;
  scroll_ = target;
  relayout(swatches_);
}

void ToolRailLayout::setOrientation(Qt::Orientation orientation) {
  if (orientation_ != orientation) {
    orientation_ = orientation;
    // Start an orientation change at its natural size. A vertical floating
    // rail's old narrow width must not make the horizontal drop preview tall.
    laying_out_ = true;
    rail_->setMinimumSize(0, 0);
    rail_->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
    rail_->resize(contentSize());
    laying_out_ = false;
  }
  relayout(swatches_);
}

void ToolRailLayout::setCoveredBottom(int pixels) {
  pixels = std::max(0, pixels);
  if (covered_bottom_ == pixels) return;
  covered_bottom_ = pixels;
  relayout(swatches_);
}

void ToolRailLayout::relayout(QWidget* swatches) {
  swatches_ = swatches;
  if (laying_out_) return;
  laying_out_ = true;
  auto children = rail_->findChildren<QWidget*>(Qt::FindDirectChildrenOnly);
  children.removeIf(is_page_button);
  int last_tool = 0;
  for (auto* child : children) {
    if (!child->property("railGeometry").isValid()) child->setProperty("railGeometry", child->geometry());
    if (child != swatches_ && !child->property("railBottom").toBool() && !child->isHidden())
      last_tool = std::max(last_tool, child->property("railGeometry").toRect().bottom());
  }
  if (swatches_) swatches_->setProperty("railGeometry", QRect(4, last_tool + 9, 40, 36));
  int footer_top = swatches_ ? last_tool + 9 + 36 + 24 : last_tool + 25;
  for (auto* child : children) {
    if (!child->property("railBottom").toBool() || child->isHidden()) continue;
    auto rect = child->property("railGeometry").toRect();
    rect.moveTop(footer_top);
    child->setProperty("railGeometry", rect);
    footer_top += rect.height() + 8;
  }
  // Bottom tools stack in order and sit together at the rail's foot.
  const int visible_height = rail_->height() - covered_bottom_;
  const int bottom_shift = std::max(0, visible_height - footer_top);
  const bool horizontal = orientation_ == Qt::Horizontal;
  // A vertical rail taller than its uncovered height pages its tools between
  // an up and a down button instead of leaving the lower tools unreachable.
  const bool overflow = !horizontal && footer_top > visible_height;
  int view_top = 0;
  int view_bottom = visible_height;
  int offset = 0;
  if (overflow) {
    view_top = kPageButtonHeight;
    view_bottom = visible_height - kPageButtonHeight - kPageButtonBottomMargin;
    max_scroll_ = std::max(0, footer_top + kPageButtonHeight - view_bottom);
    scroll_ = std::clamp(scroll_, 0, max_scroll_);
    page_step_ = std::max(kToolPitch, view_bottom - view_top - kToolPitch);
    offset = kPageButtonHeight - scroll_;
    page_up_->setGeometry(4, 0, 40, kPageButtonHeight);
    page_down_->setGeometry(4, view_bottom, 40, kPageButtonHeight);
    page_up_->setEnabled(scroll_ > 0);
    page_down_->setEnabled(scroll_ < max_scroll_);
    page_up_->raise();
    page_down_->raise();
  } else {
    scroll_ = 0;
    max_scroll_ = 0;
  }
  page_up_->setVisible(overflow);
  page_down_->setVisible(overflow);
  // Construction order need not match the visual tool order.
  std::ranges::stable_sort(children, {}, [](QWidget* child) {
    return child->property("railGeometry").toRect().top();
  });
  int x = 8;
  int row = 0;
  int previous_bottom = 7;
  const int available_width = std::max(48, rail_->width());
  for (auto* child : children) {
    const QRect rect = child->property("railGeometry").toRect();
    if (!horizontal) {
      auto placed = rect;
      if (child->property("railBottom").toBool() && !child->isHidden())
        placed.moveTop(rect.top() + bottom_shift);
      placed.translate(0, offset);
      // Tools cut by a page button move off the rail rather than being hidden,
      // so their own visibility keeps meaning "not part of the rail".
      if (overflow && (placed.top() < view_top || placed.bottom() >= view_bottom))
        placed.moveTop(-placed.height() - 64);
      child->setGeometry(placed);
      continue;
    }
    if (child->isHidden()) continue;
    int gap = std::max(0, rect.top() - previous_bottom - 1);
    if (x > 8 && x + gap + rect.height() + 8 > available_width) {
      ++row;
      x = 8;
      gap = 0;
    }
    child->setGeometry(x + gap, row * 48 + rect.x(), rect.height(), rect.width());
    x += gap + rect.height();
    previous_bottom = rect.bottom();
  }
  if (rail_->property("railHorizontal").toBool() != horizontal) {
    rail_->setProperty("railHorizontal", horizontal);
    rail_->style()->unpolish(rail_);
    rail_->style()->polish(rail_);
  }
  const int height = (row + 1) * 48;
  rail_->setMinimumSize(horizontal ? QSize(52, height) : QSize(48, footer_top));
  rail_->setMaximumSize(horizontal ? QSize(QWIDGETSIZE_MAX, height) : QSize(48, QWIDGETSIZE_MAX));
  laying_out_ = false;
}

QSize ToolRailLayout::contentSize() const {
  int length = 0;
  for (const auto* child : rail_->findChildren<QWidget*>(Qt::FindDirectChildrenOnly))
    if (!child->isHidden() && !is_page_button(child)) {
      const auto cached = child->property("railGeometry");
      length = std::max(length, (cached.isValid() ? cached.toRect() : child->geometry()).bottom());
    }
  return orientation_ == Qt::Horizontal ? QSize(length + 9, 48) : QSize(48, length + 9);
}

bool ToolRailLayout::eventFilter(QObject* watched, QEvent* event) {
  if (event->type() == QEvent::Resize) relayout(swatches_);
  return QObject::eventFilter(watched, event);
}

}  // namespace vecto::ui::windows
