#include "interface_preferences.hpp"
#include "application_settings.hpp"

#include <QtCore/QSettings>
#include <QtGui/QGuiApplication>
#include <QtGui/QScreen>
#include <QtGui/QWindow>
#include <QtGui/private/qhighdpiscaling_p.h>
#include <QtGui/qpa/qplatformscreen.h>
#include <QtGui/qpa/qplatformwindow.h>
#include <QtGui/qpa/qwindowsysteminterface.h>

#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {

constexpr auto scale_key = "interface/uiScalePercent";

bool valid_scale(int percent) {
  return std::find(ui_scale_percentages.begin(), ui_scale_percentages.end(), percent) !=
      ui_scale_percentages.end();
}

struct ScaleState {
  QByteArray desktop_factor{qgetenv("QT_SCALE_FACTOR")};
  int percent{100};

  ScaleState() {
    auto settings = application_settings();
    const int saved = settings.value(QLatin1String(scale_key), 100).toInt();
    if (valid_scale(saved)) percent = saved;
    update_environment();
  }

  void update_environment() const {
    if (percent == 100) {
      if (desktop_factor.isNull()) qunsetenv("QT_SCALE_FACTOR");
      else qputenv("QT_SCALE_FACTOR", desktop_factor);
      return;
    }
    bool ok{};
    double factor = desktop_factor.toDouble(&ok);
    if (!ok || !std::isfinite(factor) || factor <= 0.0) factor = 1.0;
    qputenv("QT_SCALE_FACTOR", QByteArray::number(factor * percent / 100.0, 'g', 16));
  }
};

ScaleState& scale_state() {
  static ScaleState state;
  return state;
}

void refresh_window_scaling() {
  // Qt has no public live global-scale setter. Keep this Qt 6.8.4-specific
  // adapter here and requalify it when upgrading the pinned SDK. Reinitializing
  // the global multiplier preserves Qt's native per-monitor DPI/hotplug logic.
  static_assert(QT_VERSION == QT_VERSION_CHECK(6, 8, 4));
  // The rounding policy was resolved at startup; Qt's public policy setter is
  // startup-only, so retain it while re-reading the scale configuration.
  const auto rounding_policy = qgetenv("QT_SCALE_FACTOR_ROUNDING_POLICY");
  qunsetenv("QT_SCALE_FACTOR_ROUNDING_POLICY");
  QHighDpiScaling::initHighDpiScaling();
  if (!rounding_policy.isNull()) qputenv("QT_SCALE_FACTOR_ROUNDING_POLICY", rounding_policy);
  QHighDpiScaling::updateHighDpiScaling();

  for (auto* screen : QGuiApplication::screens()) {
    if (auto* native = screen->handle()) {
      QWindowSystemInterface::handleScreenGeometryChange(
          screen, native->geometry(), native->availableGeometry());
    }
  }
  // Keep native window bounds and let layouts use the new logical space. This
  // also refreshes backing stores, native child windows and pointer mapping.
  for (auto* window : QGuiApplication::allWindows()) {
    QWindowSystemInterface::handleWindowDevicePixelRatioChanged(window);
    if (auto* native = window->handle()) {
      QWindowSystemInterface::handleGeometryChange(window, native->geometry());
    }
  }
  QWindowSystemInterface::flushWindowSystemEvents(QEventLoop::ExcludeUserInputEvents);
}

}  // namespace

void initialize_ui_scaling() { (void)scale_state(); }

int ui_scale_percent() { return scale_state().percent; }

bool set_ui_scale_percent(int percent) {
  if (!valid_scale(percent)) return false;
  auto& state = scale_state();
  if (state.percent == percent) return true;
  auto settings = application_settings();
  settings.setValue(QLatin1String(scale_key), percent);
  settings.sync();
  if (settings.status() != QSettings::NoError) return false;
  state.percent = percent;
  state.update_environment();
  refresh_window_scaling();
  return true;
}

}  // namespace vecto::ui::windows
