#pragma once
// ICC-002 calibrated monitor presentation (view/application state, never document
// state). Discovers the ICC profile of the screen that shows the canvas, compiles
// the qualified display transform off the UI thread and publishes it to the canvas
// presenter and swatch controls. Unavailable or unsupported profiles fall back to
// sRGB with a stated reason.
#include "vecto/color/display_transform.hpp"

#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QString>
#include <QtCore/QTimer>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

class QMenu;
class QScreen;
class QWidget;

namespace vecto::ui::windows {

// Platform-neutral display-profile contract: the bytes assigned to one screen.
struct DisplayProfileSource final {
  std::vector<std::uint8_t> bytes;  // Empty: no profile is available.
  std::string origin;               // Where the bytes came from (diagnostics).
  std::string unavailable_reason;   // Set when bytes is empty.
};

// Platform seam. query runs on the UI thread and must not block on anything but a
// display-server round trip. watcher keeps native change notification alive.
struct DisplayProfileProvider final {
  std::function<DisplayProfileSource(const QScreen&)> query;
  std::shared_ptr<void> watcher;
};

// X11: per-output XRandR _ICC_PROFILE, then root _ICC_PROFILE/_ICC_PROFILE_n.
// Windows: the color profile associated with the screen's display device. Other
// platforms (macOS, Wayland) report "not available" and present sRGB.
// changed is invoked on the UI thread when profiles or outputs change.
[[nodiscard]] DisplayProfileProvider make_platform_display_profile_provider(std::function<void()> changed);

class DisplayProfileMonitor final : public QObject {
 public:
  struct State final {
    std::shared_ptr<const color::DisplayTransform> transform;  // Null: sRGB.
    QString summary;  // Menu line, e.g. "Display: <profile>".
    QString detail;   // Tooltip: origin, identity, error or fallback reason.
  };
  // apply presents the state on the canvas; false means the presenter could not
  // use the transform, which then falls back to sRGB.
  using Apply = std::function<bool(const State&)>;

  DisplayProfileMonitor(QWidget& view, DisplayProfileProvider provider, Apply apply,
                        bool enabled, QObject* parent = nullptr);
  void set_enabled(bool enabled);
  [[nodiscard]] bool enabled() const noexcept { return enabled_; }
  // Debounced rediscovery (screen change, profile change, hot-plug).
  void schedule_refresh();
  // Immediate rediscovery; compilation still completes on a worker.
  void refresh();
  [[nodiscard]] const State& state() const noexcept { return state_; }
  // Invoked after each published state change (menus, tests).
  std::function<void()> changed;

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  void publish(State state);

  QPointer<QWidget> view_;
  DisplayProfileProvider provider_;
  Apply apply_;
  bool enabled_{true};
  QTimer debounce_;
  std::uint64_t generation_{};
  State state_;
};

// View > Color Preview entries: a persisted "Use Monitor Profile" toggle (default
// on) and a disabled line naming the active display profile. Defined with the
// platform provider (desktop executable only).
DisplayProfileMonitor* install_display_profile_menu(QMenu& menu, QWidget& view,
                                                    DisplayProfileMonitor::Apply apply);

}  // namespace vecto::ui::windows
