#pragma once

#include "vecto/core/action_result.hpp"
#include "vecto/core/editor_types.hpp"
#include <QtCore/QPointer>
#include <QtWidgets/QDialog>
#include <QtWidgets/QWidget>
#include <array>
#include <functional>

class QToolButton;
namespace vecto::ui::windows {
class TimelineKeySelectionBar final : public QWidget {
 public:
  TimelineKeySelectionBar(core::EditorServices&, std::function<void(const core::ActionResult&)>, QWidget* parent);
  void place(double center);
  bool editing() const;
 protected:
  void paintEvent(QPaintEvent*) override;
 private:
  void invoke(int index, QWidget* anchor);
  core::EditorServices& editor_; // Borrowed from the owning desktop.
  std::function<void(const core::ActionResult&)> command_;
  std::array<QToolButton*, 7> buttons_{};
  QPointer<QDialog> popup_;
  bool invoking_{};
};
} // namespace vecto::ui::windows
