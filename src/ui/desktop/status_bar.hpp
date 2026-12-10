#pragma once
// The window's bottom strip: active-tool key hints and the latest message, then the
// evaluation state, live memory and the canvas zoom controls.
#include "desktop_shell.hpp"
#include "status_hints.hpp"
#include "vecto/core/canvas_view_rotation.hpp"

#include <QtWidgets/QWidget>

class QLabel;
class QPushButton;
class QTimer;

namespace vecto_desktop {

class StatusBar final : public QWidget {
 public:
  StatusBar(DesktopShell& shell, QWidget* parent);

  // Info messages fade after a few seconds; warnings stay a little longer.
  void show_message(const QString& message, StatusTone tone = StatusTone::info);
  [[nodiscard]] QString message() const;
  // Renderer failures stay highlighted until a canvas message replaces them; a later message
  // shows over the alert until it fades.
  void show_alert(const QString& message);
  void show_canvas_message(const QString& message);
  // Shows the active tool's key hints, the evaluation state and any evaluation warning.
  void sync();

 protected:
  void resizeEvent(QResizeEvent* event) override;

 private:
  void show_zoom(double scale);
  // The view rotation readout shows only while the view is turned or mirrored.
  void show_view_rotation(vecto::core::CanvasViewRotation rotation);
  [[nodiscard]] int zoom_width() const;
  // Vecto's resident RAM and the GPU memory still available to it, once a second.
  void show_memory();
  void show_evaluation();
  void layout_contents();
  // The alert, else the evaluation warning, else the latest message, else tool state.
  void show_current_message();

  DesktopShell& shell_;
  StatusHints* hints_{};
  QTimer* message_timer_{};
  QString message_;
  StatusTone message_tone_{StatusTone::info};
  QString alert_;
  QString evaluation_warning_;
  QString tool_state_;
  QWidget* zoom_controls_{};
  QWidget* memory_{};
  int memory_width_{};
  int evaluation_width_{};
  QLabel* evaluation_{};
  QLabel* ram_{};
  QLabel* vram_{};
  QPushButton* zoom_percent_{};
  QPushButton* view_rotation_{};
};

}  // namespace vecto_desktop
