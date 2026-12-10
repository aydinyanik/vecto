#pragma once

#include <initializer_list>

class QWidget;

namespace vecto::ui::windows {

// Lays out one inspector row of numeric fields, such as Position X | Y | Z.
// The fields share the row equally and Tab walks them left to right before it
// leaves the row. Pass fields created with `row` as their parent.
void fill_axis_row(QWidget& row, std::initializer_list<QWidget*> fields);

}  // namespace vecto::ui::windows
