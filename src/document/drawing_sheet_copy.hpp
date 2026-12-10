#pragma once
#include "vecto/core/drawing_sheet.hpp"
#include <functional>
namespace vecto::core {
// Remap drawing and easing references together when a hierarchy is duplicated.
void remap_drawing_sheet(DrawingSheetIntent& sheet, const std::function<Uuid(const Uuid&)>& mapped);
}
