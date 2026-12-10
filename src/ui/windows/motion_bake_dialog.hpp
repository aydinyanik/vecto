#pragma once

#include "ui_theme.hpp"
#include "motion_bake_preview.hpp"
#include "../numeric_field.hpp"
#include "vecto/core/editor_types.hpp"
#include <QtCore/QSignalBlocker>
#include <QtCore/QTimer>
#include <QtGui/QCloseEvent>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDialog>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QSlider>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <exception>
#include <mutex>
#include <thread>

namespace vecto::ui::windows {
class MotionBakeDialog final : public QDialog {
 public:
  MotionBakeDialog(core::EditorServices& editor, core::MotionBakeRequest request,
      std::function<void(const core::ActionResult&)> changed, QWidget* parent);
  void reject() override;
 protected:
  void closeEvent(QCloseEvent* event) override;
 private:
  static int slider_position(double tolerance);
  void set_tolerance(double tolerance);
  void schedule();
  void start_work();
  void poll();
  core::EditorServices& editor_; std::function<void(const core::ActionResult&)> changed_;
  core::MotionBakeRequest request_;
  QPlainTextEdit* summary_{}; QLabel* status_{}; QPushButton *apply_{}, *cancel_{};
  QSlider* detail_{}; ui::ScrubbableDoubleSpinBox* error_{}; QComboBox* tracks_{}; MotionBakePreview* preview_{};
  QTimer timer_, refresh_timer_; bool running_{}, close_when_done_{}, restart_{}, numeric_editing_{};
  double numeric_before_{}; int preview_track_{};
  std::uint64_t generation_{}, launched_{};
  std::atomic<bool> completed_{}; std::mutex mutex_;
  std::optional<core::MotionBakeResult> pending_, prepared_;
  std::jthread worker_;  // Stop/join before any worker-accessed member is destroyed.
};
void show_motion_bake(core::EditorServices& editor, core::MotionBakeRequest request,
    std::function<void(const core::ActionResult&)> changed, QWidget* parent);
}  // namespace vecto::ui::windows
