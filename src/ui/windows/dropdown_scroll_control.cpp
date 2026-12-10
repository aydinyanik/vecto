#include "dropdown_scroll_control.hpp"
#include "attribute_help.hpp"
#include "../tablet_input.hpp"

namespace vecto::ui::windows {

DropdownScrollButton::DropdownScrollButton(QAbstractItemView* view, Qt::ArrowType arrow, QWidget* parent)
  : QToolButton(parent), view_(view), action_(arrow == Qt::UpArrow
          ? QAbstractSlider::SliderSingleStepSub : QAbstractSlider::SliderSingleStepAdd) {
  setObjectName(arrow == Qt::UpArrow ? "dropdownScrollUp" : "dropdownScrollDown");
  setAccessibleName(arrow == Qt::UpArrow ? "Scroll choices up" : "Scroll choices down");
  setArrowType(arrow);
  setFocusPolicy(Qt::NoFocus);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  bind_attribute_help(this, arrow == Qt::UpArrow
      ? QStringLiteral("dropdown.scroll_up") : QStringLiteral("dropdown.scroll_down"));
  timer_.setInterval(60);
  connect(&timer_, &QTimer::timeout, this, [this] { scroll(); });
  connect(this, &QToolButton::clicked, this, [this] { scroll(); });
}

void DropdownScrollButton::enterEvent(QEnterEvent* event) {
  QToolButton::enterEvent(event);
  if (isEnabled() && !vecto::ui::TabletInput::parked_pointer(*event)) { scroll(); timer_.start(); }
}

void DropdownScrollButton::leaveEvent(QEvent* event) { timer_.stop(); QToolButton::leaveEvent(event); }

void DropdownScrollButton::hideEvent(QHideEvent* event) { timer_.stop(); QToolButton::hideEvent(event); }

void DropdownScrollButton::scroll() {
  if (!view_ || !isVisible() || !isEnabled()) { timer_.stop(); return; }
  view_->verticalScrollBar()->triggerAction(action_);
}

DropdownScrollControl::DropdownScrollControl(QComboBox* combo)
  : QObject(combo), combo_(combo) {
  combo_->setMaxVisibleItems(2 * std::min(combo_->maxVisibleItems(), 12));
  combo_->installEventFilter(this); attachView();
}

bool DropdownScrollControl::eventFilter(QObject* watched, QEvent* event) {
  if (watched == combo_ && (event->type() == QEvent::Show || event->type() == QEvent::MouseButtonPress ||
      event->type() == QEvent::KeyPress || event->type() == QEvent::StyleChange)) attachView();
  if (watched == view_ && event->type() == QEvent::Show) ensureButtons();
  if (watched == view_ && (event->type() == QEvent::Show || event->type() == QEvent::Resize))
    QTimer::singleShot(0, this, [this] { refresh(); });
  return false;
}

void DropdownScrollControl::attachView() {
  auto* view = combo_->view();
  if (view == view_) return;
  if (view_) { view_->removeEventFilter(this); disconnect(view_->verticalScrollBar(), nullptr, this, nullptr); }
  delete up_; delete down_;
  view_ = view; view_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  view_->installEventFilter(this);
  connect(view_->verticalScrollBar(), &QScrollBar::rangeChanged, this, [this] { refresh(); });
  connect(view_->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] { refresh(); });
  if (view_->isVisible()) ensureButtons();
}

void DropdownScrollControl::ensureButtons() {
  if (up_ || !view_) return;
  auto* popup = view_->window(); auto* layout = qobject_cast<QBoxLayout*>(popup->layout());
  if (!layout) return;
  up_ = new DropdownScrollButton(view_, Qt::UpArrow, popup);
  down_ = new DropdownScrollButton(view_, Qt::DownArrow, popup);
  up_->hide();
  down_->hide();
  layout->insertWidget(layout->indexOf(view_), up_);
  layout->insertWidget(layout->indexOf(view_) + 1, down_);
  refresh();
}

void DropdownScrollControl::refresh() {
  if (!view_ || !up_ || !down_) return;
  const auto* bar = view_->verticalScrollBar();
  const bool overflow = combo_->count() > combo_->maxVisibleItems() &&
      bar->maximum() > bar->minimum();
  up_->setVisible(overflow); down_->setVisible(overflow);
  up_->setEnabled(bar->value() > bar->minimum()); down_->setEnabled(bar->value() < bar->maximum());
}

}  // namespace vecto::ui::windows
