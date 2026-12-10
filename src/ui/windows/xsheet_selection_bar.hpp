#pragma once
#include "vecto/core/action_result.hpp"
#include "vecto/core/editor_types.hpp"

#include <QtWidgets/QWidget>
#include <functional>

namespace vecto::ui::windows {

// Icon-only commands for the Xsheet's selected cells, floating beside them.
class XsheetSelectionBar final : public QWidget {
 public:
  XsheetSelectionBar(core::EditorServices& editor, std::function<void(core::ActionResult)> command, QWidget* viewport);
  // `cells` bounds the selected cells in viewport coordinates; an empty rectangle
  // hides the bar. Without room on their right, it sits on their left.
  void place(QRectF cells, int top);

 protected:
  void paintEvent(QPaintEvent* event) override;
};

}  // namespace vecto::ui::windows
