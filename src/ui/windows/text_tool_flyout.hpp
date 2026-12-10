#pragma once

#include "flyout_tool_button.hpp"
#include "ui_icons.hpp"
#include <QtCore/QSignalBlocker>
#include <QtGui/QScreen>
#include <QtWidgets/QApplication>
#include <QtWidgets/QMenu>
#include <algorithm>
#include <functional>

namespace vecto::ui::windows {

// One rail slot; uses the same quick-click, corner and hold gestures as Shapes.
// Tool actions stay explicit so shortcuts/search never invoke the remembered
// default by accident. Font Manager is a utility, not a remembered canvas tool.
class TextToolFlyout final : public FlyoutToolButton {
 public:
  TextToolFlyout(std::function<void()> text, std::function<void()> artistic,
                 std::function<void()> fonts, QWidget* parent = nullptr);

  QMenu* popupMenu() const;
  QAction* textAction() const;
  QAction* artisticAction() const;
  QAction* fontManagerAction() const;

  void setActiveTools(bool text, bool artistic);

 private:
  void remember(QAction* action);

  QMenu* menu_{};
  QAction *text_{}, *artistic_{}, *fonts_{};
};

} // namespace vecto::ui::windows
