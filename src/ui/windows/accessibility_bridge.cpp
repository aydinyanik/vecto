#include "accessibility_bridge.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <QtCore/QAbstractNativeEventFilter>
#include <QtCore/QByteArray>
#include <QtCore/QCoreApplication>
#endif

#include <QtGui/QAccessible>
#include <QtGui/private/qguiapplication_p.h>
#include <QtGui/qpa/qplatformaccessibility.h>
#include <QtGui/qpa/qplatformintegration.h>

namespace vecto::ui::windows {
namespace {

void switch_platform_accessibility_off() {
  auto* integration = QGuiApplicationPrivate::platformIntegration();
  auto* accessibility = integration ? integration->accessibility() : nullptr;
  if (accessibility && accessibility->isActive()) accessibility->setActive(false);
}

// Qt has no setting that keeps accessibility off: the platform switches it on when a
// screen reader or another assistive client appears (the AT-SPI bus on Linux, the first
// accessibility query on macOS). Qt announces that switch before it acts on it, so
// switching straight back off here stops Linux from registering the application on the
// accessibility bus, and on every platform keeps widgets from building accessibility
// updates on the UI thread. macOS still answers a direct query from an assistive client.
class AccessibilityOff final : public QAccessible::ActivationObserver {
 public:
  void accessibilityActiveChanged(bool active) override {
    if (active) switch_platform_accessibility_off();
  }
};

#ifdef _WIN32
// Windows asks a window for its accessible object with WM_GETOBJECT, and Qt switches
// accessibility on again for every such request. Answering "no object" means Qt is never
// asked, and Windows falls back to its plain description of the window.
class AccessibilityRequestBlock final : public QAbstractNativeEventFilter {
 public:
  bool nativeEventFilter(const QByteArray& type, void* message, qintptr* result) override {
    if (type != "windows_generic_MSG") return false;
    const auto* msg = static_cast<const MSG*>(message);
    if (msg->message != WM_GETOBJECT) return false;
    if (result) *result = 0;
    return true;
  }
};
#endif

}  // namespace

void disable_accessibility_bridge() {
  static AccessibilityOff off;
  QAccessible::installActivationObserver(&off);
  // A client that was already running may have switched it on during startup.
  switch_platform_accessibility_off();
#ifdef _WIN32
  static AccessibilityRequestBlock block;
  if (auto* application = QCoreApplication::instance()) application->installNativeEventFilter(&block);
#endif
}

}  // namespace vecto::ui::windows
