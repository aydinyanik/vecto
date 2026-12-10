#pragma once

#include <QtCore/QPointer>
#include <QtCore/QString>
#include <QtCore/QTimer>
#include <QtWidgets/QWidget>
#include <functional>

namespace vecto::ui::windows {

// Transient startup chrome; no document state or minimum display delay.
class StartupSplash final : public QWidget {
 public:
  StartupSplash();
  // Complete the native exposure handshake before synchronous workspace setup.
  void start();
  // Completed startup milestones, in [0, 1]; painted immediately without pumping
  // events into the workspace while its widgets are still being constructed.
  void set_progress(const QString& status, double progress);
  // Borrows window; readiness is called only while that window still exists.
  void finish_when_ready(QWidget& window, std::function<bool()> readiness);

 protected:
  void paintEvent(QPaintEvent*) override;
  void showEvent(QShowEvent*) override;
  void hideEvent(QHideEvent*) override;

 private:
  void tick();
  QTimer readiness_timer_;
  double progress_{};
  QString status_;
  QString build_label_;
  QPointer<QWidget> window_;
  std::function<bool()> readiness_;
};

}  // namespace vecto::ui::windows
