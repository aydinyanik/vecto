#pragma once
// The bottom timeline: the transport with its curve and graph editors, the
// expand toggle and the height handle.
#include "desktop_shell.hpp"

#include <QtWidgets/QFrame>

#include <functional>

class QPushButton;
namespace vecto::ui::windows {
class TimelinePanel;
class TimelineResizeHandle;
}

namespace vecto_desktop {

class TimelineDock final : public QFrame {
 public:
  // `edited` runs after a timeline edit changed the document.
  TimelineDock(DesktopShell& shell, std::function<void()> edited, QWidget* parent);

  [[nodiscard]] vecto::ui::windows::TimelinePanel* transport() const noexcept { return transport_; }
  [[nodiscard]] vecto::ui::windows::TimelineResizeHandle* resize_handle() const noexcept { return resize_handle_; }
  [[nodiscard]] QPushButton* toggle_button() const noexcept { return toggle_; }
  // The timeline keeps its key events (graph Delete, numeric field Escape) from the canvas.
  [[nodiscard]] bool owns_key_events(const QWidget* widget) const;
  void sync(QJsonObject* section_timings, bool position_tangent_preview);
  // Places the dock and its parts; `forced_collapse` when the window is too short to expand it.
  void apply_layout(const QRect& geometry, bool forced_collapse);

 private:
  DesktopShell& shell_;
  vecto::ui::windows::TimelineResizeHandle* resize_handle_{};
  QPushButton* toggle_{};
  vecto::ui::windows::TimelinePanel* transport_{};
};

}  // namespace vecto_desktop
