#include "desktop_window.hpp"

#include <QtWidgets/QMenu>

namespace vecto_desktop {
void VectoWindow::ensure_pixel_selection_context() {
  if (pixel_selection_context_) return;
  pixel_selection_context_ = new PixelSelectionBar(*this, [this] { refresh_pixel_selection_context(); }, context_);
  apply_layout();
}

void VectoWindow::ensure_fill_context() {
  if (fill_context_) return;
  fill_context_ = new FillBar(*this, [this] { refresh_fill_context(); }, context_);
  apply_layout();
}

void VectoWindow::ensure_paint_field_context() {
  if (paint_field_context_) return;
  paint_field_context_ = new PaintBar(*this, canvas_);
  paint_field_context_->hide();
}

void VectoWindow::refresh_pixel_selection_context() {
  if (!canvas_ || !tool_rail_) return;
  const auto active = canvas_->pixel_selection_tool_active() || canvas_->pixel_move_active() || canvas_->pixel_transform_active();
  tool_rail_->pixel_select_tool()->setChecked(canvas_->pixel_selection_tool_active());
  tool_rail_->sync_pixel_select_mode(static_cast<int>(canvas_->pixel_selection_options().shape));
  if (active) ensure_pixel_selection_context();
  if (!pixel_selection_context_) return;
  pixel_selection_context_->setVisible(active);
  if (active) { pixel_selection_context_->refresh_values(); pixel_selection_context_->raise(); }
}

void VectoWindow::refresh_fill_context() {
  if (!canvas_ || !tool_rail_) return;
  const bool active = canvas_->fill_tool_active();
  tool_rail_->fill_tool()->setChecked(active);
  if (active) ensure_fill_context();
  if (!fill_context_) return;
  fill_context_->setVisible(active);
  if (active) { fill_context_->refresh_values(); fill_context_->raise(); }
}

bool VectoWindow::thumbnail_selection_available() const {
  return (canvas_->pixel_selection_tool_active() || canvas_->pixel_move_active() || canvas_->paint_brush_tool_active() ||
          canvas_->fill_tool_active()) && editor_.paint_layers.pixel_selection_target();
}

// Layer thumbnail modifiers: Ctrl loads, +Shift adds, +Alt subtracts,
// +Shift+Alt intersects.
void VectoWindow::load_thumbnail_selection(vecto::core::Uuid id, Qt::KeyboardModifiers modifiers) {
  using vecto::core::PixelSelectionCombine;
  const bool shift = modifiers.testFlag(Qt::ShiftModifier), alt = modifiers.testFlag(Qt::AltModifier);
  const auto combine = shift && alt ? PixelSelectionCombine::intersect : shift ? PixelSelectionCombine::add
      : alt ? PixelSelectionCombine::subtract : PixelSelectionCombine::replace;
  (void)canvas_->load_layer_selection(id, combine, false);
}

bool VectoWindow::show_thumbnail_selection_menu(vecto::core::Uuid id, QPoint global) {
  if (!thumbnail_selection_available()) return false;
  using vecto::core::PixelSelectionCombine;
  QMenu menu(object_manager_->tree());
  // Text after the tab shows in the menu's shortcut column.
  const auto add = [&](const char* label, PixelSelectionCombine combine, bool invert) {
    auto* action = menu.addAction(QString::fromUtf8(label));
    connect(action, &QAction::triggered, this, [this, id, combine, invert] { (void)canvas_->load_layer_selection(id, combine, invert); });
  };
  add("Load Selection\tCtrl+Click", PixelSelectionCombine::replace, false);
  add("Add to Selection\tCtrl+Shift+Click", PixelSelectionCombine::add, false);
  add("Subtract from Selection\tCtrl+Alt+Click", PixelSelectionCombine::subtract, false);
  add("Intersect with Selection\tCtrl+Shift+Alt+Click", PixelSelectionCombine::intersect, false);
  menu.addSeparator();
  add("Load Inverted Selection", PixelSelectionCombine::replace, true);
  add("Add Inverted to Selection", PixelSelectionCombine::add, true);
  add("Subtract Inverted from Selection", PixelSelectionCombine::subtract, true);
  menu.exec(global);
  return true;
}
} // namespace vecto_desktop
