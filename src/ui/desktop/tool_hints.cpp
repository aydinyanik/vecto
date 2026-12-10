#include "tool_hints.hpp"

#include "../windows/paint_field_brush.hpp"
#include "../windows/product_canvas.hpp"

namespace vecto_desktop {

namespace {
StatusHint hint(std::initializer_list<const char*> keys, const char* action) {
  StatusHint result;
  for (const char* key : keys) result.keys << QString::fromUtf8(key);
  result.action = QString::fromUtf8(action);
  return result;
}

// Kept in step with the canvas input handlers; navigation closes every list.
ToolHints tool_hints(const vecto::ui::windows::ProductCanvas& canvas) {
  if (canvas.pixel_selection_tool_active())
    return {"Pixel Select", {hint({"LMB"}, "Select"), hint({"Shift"}, "Add · mid-drag: square"), hint({"Alt"}, "Subtract · mid-drag: from center"),
        hint({"Shift", "Alt"}, "Intersect"), hint({"Ctrl"}, "Drag transforms pixels"),
        hint({"Ctrl", "Alt"}, "Drag duplicates"), hint({"Enter"}, "Apply"), hint({"Esc"}, "Cancel"),
        hint({"[", "]"}, "Brush size")}};
  if (canvas.fill_tool_active())
    return {"Fill", {hint({"LMB"}, "Fill the highlighted region; with no Paint Layer selected, make a new filled layer"),
        hint({"Hover"}, "Preview region and gap closures")}};
  if (canvas.shape_builder_tool_active())
    return {"Shape Builder", {hint({"LMB"}, "Paint regions"), hint({"Alt"}, "Remove paint"),
        hint({"Shift", "LMB"}, "Add source curve"), hint({"RMB"}, "Confirm"), hint({"Esc"}, "Cancel")}};
  if (canvas.primitive_tool_active())
    return {"Shapes", {hint({"LMB"}, "Drag to draw"), hint({"Shift"}, "Square · 45° lines"),
        hint({"Alt"}, "From center"), hint({"Esc"}, "Cancel")}};
  if (canvas.knife_tool_active())
    return {"Knife", {hint({"LMB"}, "Drag across selected artwork to cut"), hint({"Esc"}, "Cancel")}};
  if (canvas.blob_brush_tool_active())
    return {"Blob Brush", {hint({"LMB"}, "Paint"), hint({"Ctrl"}, "Erase"), hint({"Shift"}, "Smooth"),
        hint({"Alt"}, "Drag to resize brush"), hint({"Esc"}, "Cancel")}};
  if (canvas.twirl_tool_active())
    return {"Twirl", {hint({"LMB"}, "Hold over curves to twirl"), hint({"Ctrl"}, "Reverse"),
        hint({"Alt"}, "Drag to resize brush"), hint({"Esc"}, "Cancel")}};
  if (canvas.pencil_tool_active())
    return {"Pencil", {hint({"LMB"}, "Draw · drag a selected anchor to edit"), hint({"Esc"}, "Cancel")}};
  if (canvas.pen_tool_active())
    return {"Pen", {hint({"LMB"}, "Add point · drag for handles"), hint({"Shift"}, "90° from last point"),
        hint({"Ctrl"}, "Snap angle"), hint({"Ctrl", "LMB"}, "Delete point"),
        hint({"Backspace"}, "Undo last point"), hint({"Esc"}, "Finish path")}};
  if (canvas.node_tool_active())
    return {"Node", {hint({"LMB"}, "Select · drag point or segment"), hint({"Shift"}, "Add · constrain"),
        hint({"Ctrl"}, "Toggle"), hint({"Alt"}, "Break handles"), hint({"RMB"}, "Point menu"),
        hint({"Del"}, "Delete point"), hint({"Arrows"}, "Nudge (Shift ×10)")}};
  if (canvas.corner_tool_active())
    return {"Corner", {hint({"LMB"}, "Drag a corner to round it"), hint({"Del"}, "Remove rounding"),
        hint({"Esc"}, "Move tool")}};
  if (canvas.stroke_width_tool_active())
    return {"Stroke Width", {hint({"LMB"}, "Drag a curve to set width"), hint({"Alt"}, "One side"),
        hint({"Shift"}, "Lock position"), hint({"Del"}, "Delete width point"), hint({"Esc"}, "Cancel")}};
  if (canvas.artistic_text_tool_active())
    return {"Artistic Text", {hint({"LMB"}, "Click a curve · drag the start/end bookends"),
        hint({"Alt"}, "No snapping"), hint({"Esc"}, "Move tool")}};
  if (canvas.text_tool_active())
    return {"Text", {hint({"LMB"}, "Click for point text · drag for area text"),
        hint({"Ctrl", "Enter"}, "Commit"), hint({"Esc"}, "Cancel edit")}};
  if (canvas.gradient_tool_active())
    return {"Gradient", {hint({"LMB"}, "Drag across a fill"), hint({"Shift", "LMB"}, "Select freeform point"),
        hint({"Alt"}, "Drag clones freeform point"), hint({"Del"}, "Delete point"),
        hint({"C"}, "Hold to sample color"), hint({"Esc"}, "Cancel")}};
  if (canvas.blend_tool_active())
    return {"Blend", {hint({"LMB"}, "Pick source A, then source B"), hint({"RMB"}, "Cancel")}};
  if (canvas.point_cloud_tool_active())
    return {"Point Cloud", {hint({"LMB"}, "Paint points"), hint({"Ctrl"}, "Erase"), hint({"Shift"}, "Relax"),
        hint({"Alt"}, "Drag to resize brush"), hint({"Esc"}, "Cancel")}};
  if (canvas.paint_brush_tool_active() && vecto::ui::windows::paint_layer_base_mode() == vecto::core::PaintStrokeMode::liquify)
    return {"Paint Brush", {hint({"LMB"}, "Liquify"), hint({"Ctrl"}, "Opposite (reconstruct · bloat · other direction)"),
        hint({"Alt"}, "Drag to resize brush"), hint({"Esc"}, "Cancel")}};
  if (canvas.paint_brush_tool_active() && vecto::ui::windows::paint_layer_base_mode() == vecto::core::PaintStrokeMode::heal)
    return {"Paint Brush", {hint({"LMB"}, "Brush over a flaw to heal it"), hint({"Shift"}, "Straight line"),
        hint({"Alt"}, "Drag to resize brush"), hint({"Esc"}, "Cancel")}};
  if (canvas.paint_field_tool_active())
    return {canvas.paint_brush_tool_active() ? "Paint Brush" : "Paint Field",
        {hint({"LMB"}, "Paint"), hint({"Shift"}, "Straight line · click joins last stroke"),
         hint({"Shift", "Alt"}, "Drag: last line's end size"), hint({"Ctrl", "Shift"}, "Blur"), hint({"Ctrl"}, "Invert (erase · sharpen · pinch)"),
         hint({"Alt"}, "Drag to resize brush"), hint({"Esc"}, "Cancel")}};
  return {"Move", {hint({"LMB"}, "Select · drag to move or box select"), hint({"Shift"}, "Add · constrain"),
      hint({"Ctrl"}, "Toggle · snap rotation"), hint({"Alt"}, "Drag copy · scale from center"),
      hint({"Ctrl", "Alt"}, "Linked copy"), hint({"LMB", "x2"}, "Enter group · edit text")}};
}
}  // namespace

ToolHints active_tool_hints(const vecto::ui::windows::ProductCanvas& canvas) {
  auto result = tool_hints(canvas);
  result.hints.push_back(hint({"MMB"}, "Pan"));
  result.hints.push_back(hint({"Wheel"}, "Zoom"));
  return result;
}

}  // namespace vecto_desktop
