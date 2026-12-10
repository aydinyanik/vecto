#include "screen_loss_recovery.hpp"

#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtGui/QGuiApplication>
#include <QtGui/QScreen>
#include <QtWidgets/QApplication>
#include <QtWidgets/QWidget>

#include <utility>
#include <vector>

namespace vecto::ui::windows {

void install_screen_loss_recovery() {
  // screenRemoved arrives before Qt moves the windows, so record which ones are
  // shown now and restore them once the move has run.
  QObject::connect(qGuiApp, &QGuiApplication::screenRemoved, qGuiApp, [](QScreen* screen) {
    std::vector<std::pair<QPointer<QWidget>, Qt::WindowStates>> shown;
    for (auto* widget : QApplication::topLevelWidgets()) {
      const auto type = widget->windowType();
      if (type == Qt::Popup || type == Qt::ToolTip || !widget->isVisible() || widget->screen() != screen) continue;
      shown.emplace_back(widget, widget->windowState());
    }
    if (shown.empty()) return;
    QTimer::singleShot(0, qGuiApp, [shown = std::move(shown)] {
      for (const auto& [widget, state] : shown) {
        if (!widget || widget->isVisible()) continue;
        widget->setWindowState(state);
        widget->show();
      }
    });
  });
}

}  // namespace vecto::ui::windows
