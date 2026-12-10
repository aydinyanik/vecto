#pragma once

#include "product_canvas.hpp"

#include <QtGui/QMouseEvent>
#include <QtWidgets/QApplication>

#include <algorithm>
#include <cmath>
#include <string>

namespace vecto::ui::windows {

struct RotatedTransformOverlayRegression final {
  bool oriented_box{};
  bool local_axis_resize{};
  bool opposite_anchor_fixed{};
  bool unconstrained_corner{};
  bool alt_center_resize{};
  bool shift_proportional{};
  bool movable_pivot{};
  bool resize_retains_pivot{};
  bool rotation_uses_pivot{};
  bool pivot_escape_restores{};
  bool appropriate_cursors{};
};

RotatedTransformOverlayRegression exercise_rotated_transform_overlay_regression(
    ProductCanvas& canvas, core::EditorServices& editor, core::Uuid id, double starting_rotation);

}  // namespace vecto::ui::windows
