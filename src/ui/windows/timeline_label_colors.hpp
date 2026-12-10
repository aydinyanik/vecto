#pragma once
#include "vecto/core/document_primitives.hpp"

#include <QtCore/QPoint>
#include <QtGui/QColor>
#include <functional>
#include <vector>

class QMenu;
class QWidget;

namespace vecto::ui::windows {
// An object's label color in the timeline: stable across save/load and reorder,
// independent of sampled artwork colors.
QColor timeline_object_color(const core::Uuid& owner);

inline constexpr int kTimelineLabelColorCount = 20;
// Swatch `index` of the label colors. Hues near the orange that marks animation keys are skipped.
QColor timeline_label_color(int index);
// Adds the label-color swatches to `menu`. Picking one saves it for `targets`, runs
// `changed` and closes the menu.
void add_label_color_swatches(QMenu& menu, std::vector<core::Uuid> targets, std::function<void(QColor)> changed);
// Runs a menu of just the swatches at `global`, the first one focused.
void exec_label_color_menu(QWidget* parent, QPoint global, std::vector<core::Uuid> targets, std::function<void(QColor)> changed);
}  // namespace vecto::ui::windows
