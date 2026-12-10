#include "display_profile_monitor.hpp"
#include "color_picker_support.hpp"

#include <QtCore/QCoreApplication>
#include <QtCore/QEvent>
#include <QtCore/QThreadPool>
#include <QtGui/QGuiApplication>
#include <QtGui/QScreen>
#include <QtWidgets/QApplication>
#include <QtWidgets/QWidget>

#include <exception>
#include <utility>

namespace vecto::ui::windows {
namespace {
QString text(const std::string& value) { return QString::fromStdString(value); }

DisplayProfileMonitor::State fallback(QString summary, QString detail) {
  return {nullptr, std::move(summary), std::move(detail)};
}
}  // namespace

DisplayProfileMonitor::DisplayProfileMonitor(QWidget& view, DisplayProfileProvider provider, Apply apply,
                                             bool enabled, QObject* parent)
    : QObject(parent), view_(&view), provider_(std::move(provider)), apply_(std::move(apply)), enabled_(enabled) {
  state_ = fallback(QStringLiteral("Display: sRGB"), QStringLiteral("No monitor profile has been discovered yet."));
  debounce_.setSingleShot(true);
  debounce_.setInterval(150);
  connect(&debounce_, &QTimer::timeout, this, [this] { refresh(); });
  view.installEventFilter(this);
  // Hot-plug: Qt moves windows off removed screens and reports a screen change,
  // but profile assignment on a new output can arrive without one.
  connect(qGuiApp, &QGuiApplication::screenAdded, this, [this] { schedule_refresh(); });
  connect(qGuiApp, &QGuiApplication::screenRemoved, this, [this] { schedule_refresh(); });
  if (view.isVisible()) schedule_refresh();
}

void DisplayProfileMonitor::set_enabled(bool enabled) {
  if (enabled_ == enabled) return;
  enabled_ = enabled;
  refresh();
}

void DisplayProfileMonitor::schedule_refresh() { debounce_.start(); }

bool DisplayProfileMonitor::eventFilter(QObject* watched, QEvent* event) {
  if (watched == view_ && (event->type() == QEvent::Show || event->type() == QEvent::ScreenChangeInternal))
    schedule_refresh();
  return QObject::eventFilter(watched, event);
}

void DisplayProfileMonitor::refresh() {
  debounce_.stop();
  const auto generation = ++generation_;
  if (!enabled_) {
    publish(fallback(QStringLiteral("Display: sRGB (monitor profile off)"),
                     QStringLiteral("Use Monitor Profile is off: the canvas and swatches present sRGB.")));
    return;
  }
  QScreen* screen = view_ ? view_->screen() : nullptr;
  auto source = screen && provider_.query ? provider_.query(*screen)
                                          : DisplayProfileSource{{}, {}, "No screen shows the canvas"};
  if (source.bytes.empty()) {
    publish(fallback(QStringLiteral("Display: sRGB (fallback)"),
                     QStringLiteral("No monitor profile: %1. The canvas and swatches present sRGB.")
                         .arg(text(source.unavailable_reason))));
    return;
  }
  // Parsing, compilation and qualification run on a worker; only the newest request
  // is published. The cache makes a return to an earlier monitor immediate.
  QPointer<DisplayProfileMonitor> self(this);
  QThreadPool::globalInstance()->start([self, generation, source = std::move(source)]() mutable {
    State state;
    try {
      const auto result = color::compile_display_transform(color::icc::load(std::move(source.bytes)));
      if (result.transform) {
        const auto& transform = *result.transform;
        state.transform = result.transform;
        state.summary = QStringLiteral("Display: %1").arg(text(transform.description));
        state.detail = QStringLiteral("Monitor profile from %1 (sha256 %2). Model error %3 against the ICC reference.")
                           .arg(text(source.origin), text(transform.profile_sha256.substr(0, 12)))
                           .arg(transform.reference_error, 0, 'g', 2);
      } else {
        state = fallback(QStringLiteral("Display: sRGB (fallback)"),
                         QStringLiteral("%1 (from %2). The canvas and swatches present sRGB.")
                             .arg(text(result.fallback_reason), text(source.origin)));
      }
    } catch (const std::exception& error) {
      state = fallback(QStringLiteral("Display: sRGB (fallback)"),
                       QStringLiteral("Monitor profile from %1 could not be read: %2. The canvas and swatches present sRGB.")
                           .arg(text(source.origin), text(error.what())));
    }
    QMetaObject::invokeMethod(QCoreApplication::instance(), [self, generation, state = std::move(state)]() mutable {
      if (self && self->generation_ == generation) self->publish(std::move(state));
    }, Qt::QueuedConnection);
  });
}

void DisplayProfileMonitor::publish(State state) {
  if (state.transform == state_.transform && state.summary == state_.summary && state.detail == state_.detail) return;
  if (apply_ && !apply_(state) && state.transform) {
    state = fallback(QStringLiteral("Display: sRGB (fallback)"),
                     QStringLiteral("The canvas presenter could not use monitor profile '%1'. The canvas and "
                                    "swatches present sRGB.").arg(text(state.transform->description)));
    if (apply_) (void)apply_(state);
  }
  state_ = std::move(state);
  set_swatch_display_transform(state_.transform);
  // Swatches and pickers render through qt_color(); repaint them for the new display.
  for (auto* widget : QApplication::topLevelWidgets()) widget->update();
  if (changed) changed();
}

}  // namespace vecto::ui::windows
