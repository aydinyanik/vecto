#pragma once

#include <QtCore/QEvent>
#include <QtCore/QObject>
#include <QtCore/QTimer>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {

// Runs `timer` only while `widget` is shown, so a hidden widget's status poll
// causes no idle wakeups. Showing or hiding an ancestor also delivers these events.
inline void run_while_visible(QTimer* timer, QWidget* widget) {
  class Filter final : public QObject {
  public:
    Filter(QTimer* timer, QObject* parent) : QObject(parent), timer_(timer) {}
    bool eventFilter(QObject*, QEvent* event) override {
      if (event->type() == QEvent::Show) timer_->start();
      else if (event->type() == QEvent::Hide) timer_->stop();
      return false;
    }
  private:
    QTimer* timer_;
  };
  widget->installEventFilter(new Filter(timer, widget));
  if (widget->isVisible()) timer->start();
}

}  // namespace vecto::ui::windows
