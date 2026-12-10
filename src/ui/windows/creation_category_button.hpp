#pragma once

#include "ui_icons.hpp"

#include <QtCore/QEvent>
#include <QtCore/QTimer>
#include <QtGui/QCursor>
#include <QtGui/QPainter>
#include <QtGui/QScreen>
#include <QtWidgets/QApplication>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QStyleOptionButton>
#include <QtWidgets/QStylePainter>

#include <algorithm>

namespace vecto::ui::windows {

class CreationCategoryButton final : public QPushButton {
 public:
  explicit CreationCategoryButton(QString text, QWidget* parent = nullptr);

  void setPopupMenu(QMenu* menu);

  [[nodiscard]] QMenu* popupMenu() const noexcept;

  // Menus open upward by default; a toolbar docked at the top opens downward.
  void setPopupDownward(bool downward);

  [[nodiscard]] QSize sizeHint() const override;

 protected:
  bool event(QEvent* event) override;

  void paintEvent(QPaintEvent*) override;

 private:
  void popup();

  QMenu* menu_{};
  bool mouse_activation_{};
  bool downward_{};
};

}  // namespace vecto::ui::windows
