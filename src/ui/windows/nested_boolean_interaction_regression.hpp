#pragma once

#include "product_canvas.hpp"

#include <QtGui/QMouseEvent>
#include <QtWidgets/QApplication>

#include <cmath>

namespace vecto::ui::windows {

struct NestedBooleanMoveRegression final {
  bool authoritative_child_moved{};
  bool undo_redo{};
  [[nodiscard]] bool passed() const noexcept;
};

NestedBooleanMoveRegression exercise_nested_boolean_operand_move(
    ProductCanvas& canvas, core::EditorServices& editor, core::Uuid child,
    core::Uuid inner, core::Uuid outer);

}  // namespace vecto::ui::windows
