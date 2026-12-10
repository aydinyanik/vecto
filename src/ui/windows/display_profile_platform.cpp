// ICC-002 platform display-profile discovery and the View menu entries.
// Linux/X11: the ICC Profiles in X specification. The XRandR output property
// _ICC_PROFILE of the output named by the canvas's QScreen wins; otherwise the root
// window's _ICC_PROFILE (first monitor) or _ICC_PROFILE_n (monitor n, in RandR
// monitor order, which X servers also use for Xinerama screen numbers).
// Vulkan/Qt surfaces on X11 are not color-managed by the server or compositor, so
// Vecto supplies monitor-encoded pixels; VCGT calibration ramps stay with the loader.
// Windows: the default color profile of the display device behind the screen's
// HMONITOR (GetICMProfileW on a DC for that device). The SDR Vulkan swapchain is not
// color-managed by DWM, so Vecto supplies monitor-encoded pixels there too; the
// video card gamma ramp (VCGT) stays with the Windows calibration loader.
#include "display_profile_monitor.hpp"

#include "vecto/color/icc.hpp"

#include <QtCore/QSettings>
#include <QtGui/QAction>
#include <QtGui/QGuiApplication>
#include <QtGui/QScreen>
#include <QtWidgets/QMenu>

#if defined(__linux__)
#include <QtCore/QSocketNotifier>
#include <xcb/randr.h>
#include <xcb/xcb.h>

#include <array>
#include <cstdlib>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <QtCore/QAbstractNativeEventFilter>
#include <QtCore/QByteArray>
#include <QtCore/QCoreApplication>
#include <QtGui/qscreen_platform.h>

#include <cwchar>
#include <filesystem>
#include <fstream>
#endif

#include <memory>
#include <string>
#include <utility>

namespace vecto::ui::windows {
namespace {
#if defined(__linux__)
template <class T>
using Reply = std::unique_ptr<T, decltype(&std::free)>;
template <class T>
Reply<T> reply(T* value) { return Reply<T>(value, &std::free); }

// One private connection: Qt's own event masks and dispatch are left untouched.
class X11Profiles final {
 public:
  explicit X11Profiles(std::function<void()> changed) : changed_(std::move(changed)) {
    int screen_number = 0;
    connection_ = xcb_connect(nullptr, &screen_number);
    if (!connection_ || xcb_connection_has_error(connection_)) return;
    auto roots = xcb_setup_roots_iterator(xcb_get_setup(connection_));
    for (int i = 0; i < screen_number && roots.rem; ++i) xcb_screen_next(&roots);
    if (!roots.rem) return;
    root_ = roots.data->root;
    const auto* randr = xcb_get_extension_data(connection_, &xcb_randr_id);
    randr_event_ = randr && randr->present ? randr->first_event : 0;
    randr_ = randr && randr->present;
    for (std::size_t i = 0; i < atoms_.size(); ++i)
      atoms_[i] = atom(i == 0 ? std::string("_ICC_PROFILE") : "_ICC_PROFILE_" + std::to_string(i), false);
    const std::uint32_t mask = XCB_EVENT_MASK_PROPERTY_CHANGE;
    xcb_change_window_attributes(connection_, root_, XCB_CW_EVENT_MASK, &mask);
    if (randr_)
      xcb_randr_select_input(connection_, root_, XCB_RANDR_NOTIFY_MASK_SCREEN_CHANGE |
          XCB_RANDR_NOTIFY_MASK_CRTC_CHANGE | XCB_RANDR_NOTIFY_MASK_OUTPUT_CHANGE |
          XCB_RANDR_NOTIFY_MASK_OUTPUT_PROPERTY);
    xcb_flush(connection_);
    notifier_ = std::make_unique<QSocketNotifier>(xcb_get_file_descriptor(connection_), QSocketNotifier::Read);
    QObject::connect(notifier_.get(), &QSocketNotifier::activated, notifier_.get(), [this] { drain(); });
  }
  ~X11Profiles() {
    notifier_.reset();
    if (connection_) xcb_disconnect(connection_);
  }
  X11Profiles(const X11Profiles&) = delete;
  X11Profiles& operator=(const X11Profiles&) = delete;

  DisplayProfileSource query(const QScreen& screen) {
    if (!root_ || xcb_connection_has_error(connection_)) return {{}, {}, "The X11 display connection is unavailable"};
    const auto name = screen.name().toStdString();
    const auto output = find_output(name);
    if (output != XCB_NONE) {
      auto property = reply(xcb_randr_get_output_property_reply(connection_,
          xcb_randr_get_output_property(connection_, output, atoms_[0], XCB_GET_PROPERTY_TYPE_ANY, 0,
                                        color::icc::kMaxProfileBytes / 4, 0, 0), nullptr));
      if (property && property->format == 8 && property->num_items > 0) {
        if (property->bytes_after > 0) return {{}, {}, "The _ICC_PROFILE of output " + name + " is too large"};
        const auto* data = xcb_randr_get_output_property_data(property.get());
        return {{data, data + property->num_items}, "XRandR output " + name + " _ICC_PROFILE", {}};
      }
    }
    const auto index = monitor_index(output);
    if (index < 0 || static_cast<std::size_t>(index) >= atoms_.size())
      return {{}, {}, "No _ICC_PROFILE is assigned to output " + name};
    auto property = reply(xcb_get_property_reply(connection_,
        xcb_get_property(connection_, 0, root_, atoms_[static_cast<std::size_t>(index)], XCB_GET_PROPERTY_TYPE_ANY,
                         0, color::icc::kMaxProfileBytes / 4), nullptr));
    const auto atom_name = index == 0 ? std::string("_ICC_PROFILE") : "_ICC_PROFILE_" + std::to_string(index);
    if (!property || property->format != 8 || xcb_get_property_value_length(property.get()) <= 0)
      return {{}, {}, "No _ICC_PROFILE is assigned to output " + name + " or to root " + atom_name};
    if (property->bytes_after > 0) return {{}, {}, "The root " + atom_name + " is too large"};
    const auto* data = static_cast<const std::uint8_t*>(xcb_get_property_value(property.get()));
    return {{data, data + xcb_get_property_value_length(property.get())}, "X11 root " + atom_name, {}};
  }

 private:
  xcb_atom_t atom(const std::string& name, bool only_if_exists) {
    auto result = reply(xcb_intern_atom_reply(connection_,
        xcb_intern_atom(connection_, only_if_exists, static_cast<std::uint16_t>(name.size()), name.c_str()), nullptr));
    return result ? result->atom : XCB_ATOM_NONE;
  }
  xcb_randr_output_t find_output(const std::string& name) {
    if (!randr_) return XCB_NONE;
    auto resources = reply(xcb_randr_get_screen_resources_current_reply(connection_,
        xcb_randr_get_screen_resources_current(connection_, root_), nullptr));
    if (!resources) return XCB_NONE;
    const auto* outputs = xcb_randr_get_screen_resources_current_outputs(resources.get());
    const int count = xcb_randr_get_screen_resources_current_outputs_length(resources.get());
    for (int i = 0; i < count; ++i) {
      auto info = reply(xcb_randr_get_output_info_reply(connection_,
          xcb_randr_get_output_info(connection_, outputs[i], resources->config_timestamp), nullptr));
      if (!info) continue;
      const auto* text = reinterpret_cast<const char*>(xcb_randr_get_output_info_name(info.get()));
      if (std::string(text, static_cast<std::size_t>(xcb_randr_get_output_info_name_length(info.get()))) == name)
        return outputs[i];
    }
    return XCB_NONE;
  }
  // Root property index: the RandR 1.5 monitor containing the output. Without RandR
  // a single screen is monitor 0.
  int monitor_index(xcb_randr_output_t output) {
    if (!randr_) return 0;
    auto monitors = reply(xcb_randr_get_monitors_reply(connection_,
        xcb_randr_get_monitors(connection_, root_, 1), nullptr));
    if (!monitors) return output == XCB_NONE ? 0 : -1;
    int index = 0;
    for (auto it = xcb_randr_get_monitors_monitors_iterator(monitors.get()); it.rem;
         xcb_randr_monitor_info_next(&it), ++index) {
      const auto* members = xcb_randr_monitor_info_outputs(it.data);
      for (int i = 0; i < xcb_randr_monitor_info_outputs_length(it.data); ++i)
        if (members[i] == output) return index;
    }
    return monitors->nMonitors == 1 ? 0 : -1;
  }
  void drain() {
    bool relevant = false;
    while (auto* event = xcb_poll_for_event(connection_)) {
      const auto type = event->response_type & 0x7f;
      if (type == XCB_PROPERTY_NOTIFY) {
        const auto atom = reinterpret_cast<xcb_property_notify_event_t*>(event)->atom;
        for (const auto candidate : atoms_) relevant = relevant || atom == candidate;
      } else if (randr_ && type == randr_event_ + XCB_RANDR_NOTIFY) {
        const auto* notify = reinterpret_cast<xcb_randr_notify_event_t*>(event);
        relevant = relevant || notify->subCode != XCB_RANDR_NOTIFY_OUTPUT_PROPERTY || notify->u.op.atom == atoms_[0];
      } else if (randr_ && type == randr_event_ + XCB_RANDR_SCREEN_CHANGE_NOTIFY) {
        relevant = true;
      }
      std::free(event);
    }
    if (xcb_connection_has_error(connection_)) notifier_->setEnabled(false);
    if (relevant && changed_) changed_();
  }

  std::function<void()> changed_;
  xcb_connection_t* connection_{};
  xcb_window_t root_{};
  bool randr_{};
  std::uint8_t randr_event_{};
  std::array<xcb_atom_t, 8> atoms_{};
  std::unique_ptr<QSocketNotifier> notifier_;
};
#elif defined(_WIN32)
std::string utf8(const wchar_t* value) { return QString::fromWCharArray(value).toStdString(); }

// Display mode, device and setting broadcasts reach Qt's top-level windows. Profile
// associations made in Color Management (another process) send no broadcast, so a
// return to Vecto rediscovers as well; unchanged profiles reuse the compiled transform.
class WindowsProfiles final : public QAbstractNativeEventFilter {
 public:
  explicit WindowsProfiles(std::function<void()> changed) : changed_(std::move(changed)) {
    QCoreApplication::instance()->installNativeEventFilter(this);
    QObject::connect(qGuiApp, &QGuiApplication::applicationStateChanged, &context_,
                     [this](Qt::ApplicationState state) {
                       if (state == Qt::ApplicationActive) notify();
                     });
  }
  ~WindowsProfiles() override {
    if (auto* application = QCoreApplication::instance()) application->removeNativeEventFilter(this);
  }
  WindowsProfiles(const WindowsProfiles&) = delete;
  WindowsProfiles& operator=(const WindowsProfiles&) = delete;

  bool nativeEventFilter(const QByteArray& type, void* message, qintptr*) override {
    if (type != "windows_generic_MSG" || !message) return false;
    const auto id = static_cast<const MSG*>(message)->message;
    if (id == WM_DISPLAYCHANGE || id == WM_SETTINGCHANGE || id == WM_DEVICECHANGE) notify();
    return false;
  }

  static DisplayProfileSource query(const QScreen& screen) {
    const auto name = screen.name().toStdString();
    const auto* native = screen.nativeInterface<QNativeInterface::QWindowsScreen>();
    const HMONITOR monitor = native ? native->handle() : nullptr;
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!monitor || !GetMonitorInfoW(monitor, &info))
      return {{}, {}, "The Windows display device of screen " + name + " is unknown"};
    const auto device = utf8(info.szDevice);
    const HDC dc = CreateDCW(L"DISPLAY", info.szDevice, nullptr, nullptr);
    if (!dc) return {{}, {}, "The display device " + device + " could not be opened"};
    std::wstring path(MAX_PATH, L'\0');
    auto size = static_cast<DWORD>(path.size());
    BOOL found = GetICMProfileW(dc, &size, path.data());
    if (!found && size > path.size()) {
      path.assign(size, L'\0');
      found = GetICMProfileW(dc, &size, path.data());
    }
    DeleteDC(dc);
    if (!found) return {{}, {}, "No color profile is associated with display " + device};
    path.resize(std::wcslen(path.c_str()));
    return read(std::filesystem::path(path), device);
  }

 private:
  static DisplayProfileSource read(const std::filesystem::path& path, const std::string& device) {
    const auto origin = "Windows display " + device + " profile " + utf8(path.c_str());
    std::error_code error;
    const auto bytes = std::filesystem::file_size(path, error);
    if (error) return {{}, {}, "The profile " + utf8(path.c_str()) + " of display " + device + " cannot be read"};
    if (bytes == 0 || bytes > color::icc::kMaxProfileBytes)
      return {{}, {}, "The profile " + utf8(path.c_str()) + " of display " + device + " has an invalid size"};
    std::vector<std::uint8_t> data(static_cast<std::size_t>(bytes));
    std::ifstream file(path, std::ios::binary);
    if (!file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size())))
      return {{}, {}, "The profile " + utf8(path.c_str()) + " of display " + device + " cannot be read"};
    return {std::move(data), origin, {}};
  }
  void notify() {
    if (changed_) changed_();
  }

  std::function<void()> changed_;
  QObject context_;
};
#endif
}  // namespace

DisplayProfileProvider make_platform_display_profile_provider(std::function<void()> changed) {
#if defined(__linux__)
  if (QGuiApplication::platformName() == QStringLiteral("xcb")) {
    auto profiles = std::make_shared<X11Profiles>(std::move(changed));
    return {[profiles](const QScreen& screen) { return profiles->query(screen); }, profiles};
  }
#elif defined(_WIN32)
  if (QGuiApplication::platformName() == QStringLiteral("windows")) {
    auto profiles = std::make_shared<WindowsProfiles>(std::move(changed));
    return {[](const QScreen& screen) { return WindowsProfiles::query(screen); }, profiles};
  }
#else
  (void)changed;
#endif
  const auto platform = QGuiApplication::platformName().toStdString();
  return {[platform](const QScreen&) {
            return DisplayProfileSource{{}, {}, "Monitor profile discovery is not available on the " + platform +
                                                    " platform yet"};
          }, nullptr};
}

DisplayProfileMonitor* install_display_profile_menu(QMenu& menu, QWidget& view, DisplayProfileMonitor::Apply apply) {
  static constexpr auto key = "view/useMonitorProfile";
  auto* toggle = menu.addAction(QStringLiteral("Use Monitor Profile"));
  toggle->setObjectName(QStringLiteral("UseMonitorProfile"));
  toggle->setCheckable(true);
  toggle->setChecked(QSettings().value(QString::fromLatin1(key), true).toBool());
  toggle->setToolTip(QStringLiteral(
      "Present the canvas and color swatches through the ICC profile of the monitor that shows the "
      "canvas. Off, or without a usable profile, presents sRGB. View setting only: documents and "
      "exports are unchanged."));
  auto* active = menu.addAction(QString());
  active->setObjectName(QStringLiteral("ActiveDisplayProfile"));
  active->setEnabled(false);
  // The provider exists before the monitor; route its change signal through a slot.
  auto target = std::make_shared<QPointer<DisplayProfileMonitor>>();
  auto provider = make_platform_display_profile_provider([target] {
    if (*target) (*target)->schedule_refresh();
  });
  auto* monitor = new DisplayProfileMonitor(view, std::move(provider), std::move(apply), toggle->isChecked(), &menu);
  *target = monitor;
  const auto show = [monitor, active] {
    active->setText(monitor->state().summary);
    active->setToolTip(monitor->state().detail);
    active->setStatusTip(monitor->state().detail);
  };
  monitor->changed = show;
  show();
  QObject::connect(toggle, &QAction::toggled, monitor, [monitor](bool enabled) {
    QSettings().setValue(QString::fromLatin1(key), enabled);
    monitor->set_enabled(enabled);
  });
  return monitor;
}

}  // namespace vecto::ui::windows
