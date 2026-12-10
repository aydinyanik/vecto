#pragma once
#include "ui_icons.hpp"
#include <QtGui/QPainter>
#include <QtWidgets/QLineEdit>

namespace vecto::ui::windows {
// Paint the decorative leading icon in logical field coordinates rather than
// using QLineEdit's private action button and its platform/style size metrics.
class CommandSearchField final : public QLineEdit {
 public:
  explicit CommandSearchField(QWidget* parent = nullptr);
 protected:
  void paintEvent(QPaintEvent* event) override;
  void changeEvent(QEvent* event) override;
 private:
  QIcon icon_;
  qreal icon_dpr_{};
  void update_icon_margin();
};
} // namespace vecto::ui::windows
