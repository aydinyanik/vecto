#pragma once

#include "product_canvas.hpp"

#include <QtGui/QMouseEvent>
#include <QtWidgets/QApplication>

#include <cmath>

namespace vecto::ui::windows {

struct TextFrameMoveRegression final {
  bool moved{};
  bool handles_followed{};
  bool undone{};
};

TextFrameMoveRegression exercise_text_frame_move_regression(
    ProductCanvas& canvas, core::EditorServices& editor, const core::Uuid& id);

}  // namespace vecto::ui::windows
