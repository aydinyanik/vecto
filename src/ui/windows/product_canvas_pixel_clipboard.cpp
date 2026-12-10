// Edit › Copy, Cut and Paste of selected pixels (docs/features/painting-and-animation.md).
#include "product_canvas.hpp"

#include "object_context_menu.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/paint_layer_commands.hpp"

namespace vecto::ui::windows {

bool ProductCanvas::copy_selected_pixels(bool cut) {
  if (!pixel_selection_tool_active_ && !pixel_move_active() && !paint_brush_tool_active() && !fill_tool_active())
    return false;
  if (pixel_transform_active()) {
    status_changed_(QStringLiteral("Apply or cancel the pixel transform first"));
    return true;
  }
  // An Object selection that is shown but not applied yet is applied first.
  if (object_selection_pending()) {
    pixel_selection_command(cut ? QStringLiteral("cut") : QStringLiteral("copy"));
    return true;
  }
  const auto target = editor_.paint_layers.pixel_selection_target();
  if (!target || !editor_.paint_layers.pixel_selection_for(*target)) return false;
  if (refine_) end_refine_edge(false);
  const auto result = cut ? editor_.paint_layers.cut_selected_pixels() : editor_.paint_layers.copy_selected_pixels();
  if (!result.ok) {
    failed_(QString::fromStdString(result.message));
    return true;
  }
  mark_clipboard_pixels();
  status_changed_(cut ? QStringLiteral("Cut the selected pixels — Paste puts them on a new Paint Layer")
                      : QStringLiteral("Copied the selected pixels — Paste puts them on a new Paint Layer"));
  if (cut) {
    update_overlays();
    submit_scene();
    changed_();
  }
  return true;
}

void ProductCanvas::paste_copied_pixels() {
  if (pixel_transform_active()) {
    status_changed_(QStringLiteral("Apply or cancel the pixel transform first"));
    return;
  }
  finish_pixel_edit(false);
  if (refine_) end_refine_edge(false);
  const auto result = editor_.paint_layers.paste_pixels();
  if (!result.ok) {
    failed_(QString::fromStdString(result.message));
    return;
  }
  update_overlays();
  submit_scene();
  changed_();
}

}  // namespace vecto::ui::windows
