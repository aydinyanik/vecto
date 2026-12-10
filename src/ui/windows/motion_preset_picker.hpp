#pragma once

#include "ui_theme.hpp"
#include "motion_preset_catalog.hpp"

#include <QtCore/QElapsedTimer>
#include <QtCore/QSettings>
#include <QtCore/QTimer>
#include <QtGui/QShowEvent>
#include <QtGui/QHideEvent>
#include <QtWidgets/QCheckBox>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QButtonGroup>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QVBoxLayout>
#include <algorithm>
#include <functional>
#include <vector>

namespace vecto::ui::windows {
class MotionPresetTile final : public QAbstractButton {
 public:
  MotionPresetTile(core::MotionFamily family, core::MotionDirection direction, QWidget* parent);
  core::AnimationProcedure procedure;
 protected:
  void paintEvent(QPaintEvent*) override;
};

class MotionPresetPicker final : public QWidget {
 public:
  MotionPresetPicker(std::function<void(core::AnimationProcedure)> apply, QWidget* parent, bool embedded = false);
  ~MotionPresetPicker() override;
  void setAuditionCallbacks(std::function<bool(std::optional<core::AnimationProcedure>)> begin,
      std::function<bool(double)> tick, std::function<void()> end);
  QHBoxLayout* footerLayout() const;
  bool selectionAvailable() const;
  void setSelectionAvailable(bool available);
  std::function<void()> discardDraft;
  void pauseAudition();
  void clearSelection();
  void detachAudition();
  void setSelection(std::optional<core::AnimationProcedure> procedure, const QString& target,
                    core::MotionDirection /*default_direction*/, bool audition = true);
 protected:
  bool eventFilter(QObject* watched, QEvent* event) override;
  void showEvent(QShowEvent* event) override;
  void hideEvent(QHideEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;
 private:
  void reflow();
  void cancel_draft();
  void start_audition();
  void stop_audition();
  void update_current();
  QTimer timer_;
  QElapsedTimer clock_;
  QCheckBox* live_preview_{};
  bool embedded_{}, audition_started_{}, has_selection_{}, selection_available_{true}, reflow_queued_{};
  int columns_{};
  QGridLayout* gallery_{};
  QHBoxLayout* actions_{};
  std::vector<QWidget*> pairs_;
  std::function<bool(std::optional<core::AnimationProcedure>)> begin_;
  std::function<bool(double)> tick_;
  std::function<void()> end_;
  core::AnimationProcedure pending_;
  std::vector<MotionPresetTile*> tiles_;
  QLabel *target_label_{}, *current_label_{};
  QPushButton* apply_button_{};
  QButtonGroup* group_{};
  QScrollArea* scroll_{};
  std::function<void(core::AnimationProcedure)> apply_;
};
}  // namespace vecto::ui::windows
