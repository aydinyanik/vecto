// Paint quick settings follow the shared brush and the selection: one Paint
// Field (scalar influence), one Paint Layer (raster ink) or one Weighted Rig
// Binding (Bone weights).
void VectoWindow::refresh_paint_field_context() {
  refresh_pixel_selection_context();
  refresh_fill_context();
  const auto primary = editor_.session.selection().primary && editor_.session.selection().ordered.size() == 1
      ? editor_.session.selection().primary : std::nullopt;
  // Inside a Drawing Layer the stroke paints the exposed cel's Paint Layer, or a new
  // Paint Layer cel where the frame shows none; vector cels and in-betweens have none.
  const bool brush_active = canvas_->paint_brush_tool_active();
  tool_rail_->paint_brush_tool()->setChecked(brush_active);
  if (color_mixer_) color_mixer_->set_active(brush_active);
  context_->set_color_sets_visible(brush_active);
  if (brush_shelf_) brush_shelf_->setVisible(brush_active);
  const bool layer = brush_active || (primary && (editor_.session.displayed_document().raster.find_paint_layer(*primary) ||
                                                 canvas_->paint_layer_selected()));
  const bool weights = !layer && canvas_->selected_weighted_binding();
  // The Paint bar belongs to the Paint Brush tool, which paints Paint Layers and Paint
  // Fields alike: no bar means the canvas is not painting. Bone Weights have no tool of
  // their own, so their bar stays with the selection and its Paint toggle is the way in.
  const bool selected = !canvas_->pencil_tool_active() && !canvas_->pixel_selection_tool_active() && !canvas_->fill_tool_active() && !canvas_->pixel_move_active() &&
      ((layer && canvas_->paint_field_tool_active()) || weights);
  if (!selected && canvas_->paint_field_tool_active()) canvas_->activate_move_tool();
  if (selected) {
    ensure_paint_field_context();
    // Bone Weights has the upper toolbar row to itself; the other tools' rows are full.
    paint_field_context_->set_host(weights ? static_cast<QWidget*>(context_) : canvas_);
  }
  if (paint_field_context_) paint_field_context_->setVisible(selected);
  if (layer && attributes_panel_->paint_layer_controls()) attributes_panel_->paint_layer_controls()->refresh();
  if (!selected) return;
  paint_field_context_->refresh(layer, weights);
  // A mode's options come and go with the brush, between window layouts: the floating
  // bar follows at once, with the same limits as apply_layout.
  if (paint_field_context_->parentWidget() == canvas_) {
    const int width = std::min(std::max(360, paint_field_context_->sizeHint().width()), std::max(220, canvas_->width() - 24));
    if (paint_field_context_->width() != width) paint_field_context_->resize(width, paint_field_context_->height());
  }
}
