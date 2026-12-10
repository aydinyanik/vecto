#include "attribute_group_header.hpp"

#include <QtWidgets/QTabBar>

namespace vecto::ui::windows {

AttributeSectionDivider::AttributeSectionDivider(QWidget* parent)
  : QFrame(parent) {
  setObjectName(QStringLiteral("attributeSectionDivider"));
  setFixedHeight(2);
  setAttribute(Qt::WA_TransparentForMouseEvents);
}

AttributeSectionDivider::~AttributeSectionDivider() { delete rule_.data(); }

bool AttributeSectionDivider::event(QEvent* event) {
  const bool handled = QFrame::event(event);
  if (affects_position(event->type())) queue_sync();
  return handled;
}

bool AttributeSectionDivider::eventFilter(QObject*, QEvent* event) {
  if (affects_position(event->type())) queue_sync();
  return false;
}

void AttributeSectionDivider::paintEvent(QPaintEvent* event) {
  if (!leading_) QFrame::paintEvent(event);
}

// True when no visible content sits above this rule within the host: only tab
// bars, other rules or nothing. Hidden pages of a stack never count.
bool AttributeSectionDivider::leads_content(const QWidget* host) const {
  for (const QWidget* widget = this; widget && widget != host; widget = widget->parentWidget()) {
    const auto* parent = widget->parentWidget();
    if (!parent) break;
    for (const auto* child : parent->children()) {
      const auto* sibling = qobject_cast<const QWidget*>(child);
      if (!sibling || sibling == widget || sibling->isHidden() || sibling->isWindow()) continue;
      if (sibling->height() <= 0 || qobject_cast<const QTabBar*>(sibling)) continue;
      if (sibling->objectName() == QStringLiteral("attributeSectionDivider")) continue;
      if (sibling->geometry().bottom() < widget->y()) return false;
    }
  }
  return true;
}

bool AttributeSectionDivider::affects_position(QEvent::Type type) {
  return type == QEvent::Move || type == QEvent::Resize ||
         type == QEvent::Show || type == QEvent::Hide ||
         type == QEvent::ParentChange || type == QEvent::LayoutRequest;
}

void AttributeSectionDivider::queue_sync() {
  if (queued_) return;
  queued_ = true;
  QTimer::singleShot(0, this, [this] { queued_ = false; sync(); });
}

void AttributeSectionDivider::sync() {
  QWidget* host = nullptr;
  QWidget* viewport = nullptr;
  QList<QPointer<QWidget>> ancestors;
  for (auto* widget = parentWidget(); widget; widget = widget->parentWidget()) {
    ancestors.push_back(widget);
    if (widget->property("workspacePanelContent").toBool() || widget->property("attributeDividerInset").isValid()) { host = widget; break; }
    if (auto* scroll = qobject_cast<QAbstractScrollArea*>(widget)) {
      if (!viewport) viewport = scroll->viewport();
      ancestors.push_back(scroll->verticalScrollBar());
      ancestors.push_back(scroll->verticalScrollBar()->parentWidget());
    }
  }
  if (ancestors != ancestors_) {
    for (const auto& widget : ancestors_) if (widget) widget->removeEventFilter(this);
    ancestors_ = ancestors;
    for (const auto& widget : ancestors_) widget->installEventFilter(this);
  }
  if (!host) host = viewport;
  if (const bool leading = leads_content(host); leading != leading_) {
    leading_ = leading;
    update();
  }
  if (!host) { delete rule_.data(); return; }
  if (!rule_ || rule_->parentWidget() != host) {
    delete rule_.data();
    rule_ = new QFrame(host);
    rule_->setObjectName(QStringLiteral("attributeSectionDivider"));
    rule_->setAttribute(Qt::WA_TransparentForMouseEvents);
    rule_->setFocusPolicy(Qt::NoFocus);
  }
  QRect visible = rect();
  for (auto* widget = parentWidget(); widget; widget = widget->parentWidget()) {
    visible &= QRect(mapFrom(widget, QPoint{}), widget->size());
    if (widget == host) break;
  }
  const bool shown = !leading_ && isVisibleTo(host) && visible.height() == 2;
  rule_->setVisible(shown);
  if (shown) {
    const int inset = host->property("attributeDividerInset").isValid() ? host->property("attributeDividerInset").toInt() : 1;
    QRect bounds(inset, mapTo(host, QPoint{}).y(), host->width() - 2 * inset, 2);
    for (auto* widget = parentWidget(); widget && widget != host;
         widget = widget->parentWidget()) {
      auto* scroll = qobject_cast<QAbstractScrollArea*>(widget);
      if (!scroll) continue;
      auto* bar = scroll->verticalScrollBar();
      if (!bar->isVisible()) continue;
      // Reserve the viewport edge for the entire section, even while Qt is
      // positioning its scrollbar container or the divider sits above the thumb.
      // Ancestor-local coordinates also avoid a global/native-window round trip.
      const QRect content(scroll->viewport()->mapTo(host, QPoint{}), scroll->viewport()->size());
      if (scroll->layoutDirection() == Qt::LeftToRight)
        bounds.setRight(std::min(bounds.right(), content.right()));
      else
        bounds.setLeft(std::max(bounds.left(), content.left()));
    }
    rule_->setGeometry(bounds);
    // Stay above the host's content without restacking rules among themselves:
    // a refresh that only moves sections leaves the child order untouched.
    const auto& siblings = host->children();
    for (auto index = siblings.indexOf(rule_.data()) + 1; index < siblings.size(); ++index)
      if (auto* sibling = qobject_cast<QWidget*>(siblings[index]);
          sibling && sibling->objectName() != QStringLiteral("attributeSectionDivider")) { rule_->raise(); break; }
  }
}

AttributeGroupTitle::AttributeGroupTitle(const QString& title, QWidget* parent)
  : QLabel(title.toUpper(), parent), divider_(new AttributeSectionDivider(this)) {
  setProperty("attributeGroupTitle", true);
  setAccessibleName(title);
  setAlignment(Qt::AlignLeft | Qt::AlignBottom);
  setContentsMargins(0, 9, 0, 3);
}

void AttributeGroupTitle::resizeEvent(QResizeEvent* event) {
  QLabel::resizeEvent(event);
  divider_->setGeometry(0, 0, width(), 2);
}

}  // namespace vecto::ui::windows
