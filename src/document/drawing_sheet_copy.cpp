#include "drawing_sheet_copy.hpp"
namespace vecto::core {
void remap_drawing_sheet(DrawingSheetIntent& sheet, const std::function<Uuid(const Uuid&)>& mapped) {
  if (!sheet.show.empty()) sheet.show = mapped(sheet.show);
  for (auto& exposure : sheet.exposures) {
    if (!exposure.drawing.text().empty()) exposure.drawing = mapped(exposure.drawing);
    if (exposure.tween && !exposure.tween->easing_layer.text().empty()) exposure.tween->easing_layer = mapped(exposure.tween->easing_layer);
  }
  for (auto& take : sheet.takes) for (auto& exposure : take.exposures) {
    if (!exposure.drawing.text().empty()) exposure.drawing = mapped(exposure.drawing);
    if (exposure.tween && !exposure.tween->easing_layer.text().empty()) exposure.tween->easing_layer = mapped(exposure.tween->easing_layer);
  }
  if (auto& marks = sheet.scan_registration) marks->reference = mapped(marks->reference);
  for (auto& link : sheet.library_links) link.drawing = mapped(link.drawing);
  // Roles follow their copied drawings, re-sorted by the new IDs.
  auto roles = std::move(sheet.roles);
  sheet.roles.clear();
  for (const auto& entry : roles) set_drawing_role(sheet, mapped(entry.drawing), entry.role);
}
}
