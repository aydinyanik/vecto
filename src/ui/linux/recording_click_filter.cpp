#include "recording_click_filter.hpp"
#include "../tablet_input.hpp"
#include "../../application/recording_portal_input.hpp"
#include <QtWidgets/QApplication>
#include <QtGui/QMouseEvent>
#include <QtGui/QTabletEvent>

namespace vecto::ui::windows {
RecordingClickFilter::RecordingClickFilter(std::shared_ptr<application::PortalRecordingInput> input)
    : input_(std::move(input)) {
  qApp->installEventFilter(this);
}
RecordingClickFilter::~RecordingClickFilter() { qApp->removeEventFilter(this); }
bool RecordingClickFilter::eventFilter(QObject*, QEvent* event) {
  Qt::MouseButton button = Qt::NoButton;
  bool pressed{};
  std::uint32_t native{};
  switch (event->type()) {
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonDblClick:
    case QEvent::MouseButtonRelease: {
      const auto* mouse = static_cast<QMouseEvent*>(event);
      // The shared tablet router emits corrected mouse releases across popup and
      // system-move boundaries. The transition mask below removes duplicate delivery.
      if (mouse->source() == Qt::MouseEventNotSynthesized && ui::TabletInput::parked_pointer(*mouse)) return false;
      button = mouse->button();
      pressed = event->type() != QEvent::MouseButtonRelease;
      native = static_cast<std::uint32_t>(mouse->timestamp());
      break;
    }
    case QEvent::TabletPress:
    case QEvent::TabletRelease: {
      const auto* tablet = static_cast<QTabletEvent*>(event);
      button = tablet->button();
      pressed = event->type() == QEvent::TabletPress;
      native = static_cast<std::uint32_t>(tablet->timestamp());
      break;
    }
    default: return false;
  }
  unsigned number{};
  if (button == Qt::LeftButton) number = 1;
  else if (button == Qt::MiddleButton) number = 2;
  else if (button == Qt::RightButton) number = 3;
  else if (button == Qt::BackButton) number = 8;
  else if (button == Qt::ForwardButton) number = 9;
  if (!number) return false;
  const auto mask = 1u << number;
  // QWindow delivery and QWidget propagation observe the same transition.
  if (bool(buttons_ & mask) != pressed) {
    if (pressed) buttons_ |= mask;
    else buttons_ &= ~mask;
    input_->button(number, pressed, native);
  }
  return false;
}
}
