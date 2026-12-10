#include "product_canvas.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/snapping.hpp"
#include "vecto/core/published_frame.hpp"
#include "../system_cursor.hpp"

#include <QtWidgets/QAbstractSpinBox>
#include <QtWidgets/QApplication>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLineEdit>

namespace vecto::ui::windows {
namespace {

// True while a numeric, text or choice field (or one of its children) has focus.
bool field_has_focus() {
  for (auto* widget = QApplication::focusWidget(); widget; widget = widget->parentWidget()) {
    if (qobject_cast<QAbstractSpinBox*>(widget) || qobject_cast<QLineEdit*>(widget) || qobject_cast<QComboBox*>(widget))
      return true;
  }
  return false;
}

// Screen-space click tolerance for the Rectangle, Ellipse and Lasso marquees, in
// logical pixels. Pen tips wobble on a click; a drag that stays inside this box
// counts as a click, so zoomed out a 2x2 wobble deselects, while from 400% zoom
// one document pixel spans the tolerance and 1x1 selections remain possible.
constexpr double kMarqueeClickTolerance = 4.0;

bool is_drag_marquee(core::PixelSelectionShape shape) {
  return shape == core::PixelSelectionShape::rectangle ||
         shape == core::PixelSelectionShape::ellipse ||
         shape == core::PixelSelectionShape::lasso;
}

} // namespace

bool ProductCanvas::pixel_selection_pointer(QPointF view, Qt::KeyboardModifiers mods, int phase, Qt::MouseButton button) {
  const bool move=pixel_move_active();
  if (!pixel_selection_tool_active_ && !move && !pixel_transform_active()) return false;
  // A selected Gaussian Splat: the drawn shapes select its points (product_canvas_splat_points.cpp).
  if (!move && !pixel_transform_active() && splat_point_pointer(view, mods, phase, button)) return true;
  pointer_view_ = view;
  if (button==Qt::RightButton && phase==0 && pixel_edit_ && !pixel_edit_->transform && pixel_options_.shape==core::PixelSelectionShape::polygon) {
    if (pixel_edit_->points.size()>=3) { pixel_edit_->commit=pixel_edit_->released=true; pixel_edit_->dragging=false; request_pixel_selection(); }
    else status_changed_(QStringLiteral("Add at least three polygon points before finishing"));
    return true;
  }
  if (button != Qt::LeftButton && phase != 1) {
    if (button == Qt::RightButton && phase == 0) {
      QMenu menu(this);
      const auto add = [&](const QString& text, auto action) { connect(menu.addAction(text), &QAction::triggered, this, action); };
      add(QStringLiteral("Transform Selection Boundary"), [this] { begin_pixel_transform(false); });
      add(QStringLiteral("Transform Selected Pixels"), [this] { begin_pixel_transform(true); });
      add(QStringLiteral("Duplicate and Transform Pixels"), [this] { begin_pixel_transform(true, true); });
      menu.addSeparator();
      add(QStringLiteral("Select All Pixels"), [this] { pixel_selection_command("all"); });
      add(QStringLiteral("Deselect"), [this] { pixel_selection_command("none"); });
      add(QStringLiteral("Invert Selection"), [this] { pixel_selection_command("invert"); });
      menu.addSeparator();
      add(QStringLiteral("Mask Layer from Selection"), [this] { pixel_selection_command("mask"); });
      menu.exec(mapToGlobal(view.toPoint()));
    }
    return true;
  }
  if (pixel_edit_ && pixel_edit_->commit) return true;
  if (refine_) return refine_edge_pointer(view, mods, phase);
  // Object and Magnetic Lasso own their gestures; Ctrl still moves pixels.
  const bool smart_mode = pixel_options_.shape == core::PixelSelectionShape::object ||
                          pixel_options_.shape == core::PixelSelectionShape::magnetic;
  const bool starts_move = !pixel_edit_ && phase == 0 && (move || mods.testFlag(Qt::ControlModifier));
  if (smart_mode && !move && !pixel_transform_active() && !starts_move) {
    return pixel_options_.shape == core::PixelSelectionShape::object ? object_selection_pointer(view, mods, phase)
                                                                     : magnetic_selection_pointer(view, mods, phase);
  }
  if (phase == 0 && !pixel_edit_) {
    if (move || mods.testFlag(Qt::ControlModifier)) {
      begin_pixel_transform(true, mods.testFlag(Qt::AltModifier));
      if (pixel_edit_) pixel_edit_->auto_apply=move;
    }
    else if (!prepare_pixel_edit()) return true;
  }
  if (!pixel_edit_) {
    // A finished Polygon leaves its last snap shown until the pointer moves.
    if (active_snap_) {
      active_snap_.reset();
      update_overlays();
    }
    setCursor(system_cursor(move ? Qt::SizeAllCursor : Qt::CrossCursor)); pixel_overlay_dirty_=true; return true;
  }
  auto& edit = *pixel_edit_;
  // Rectangle, Ellipse and Polygon points snap; freehand Lasso strokes and pixel
  // transforms do not.
  const auto shape_snaps = pixel_options_.shape == core::PixelSelectionShape::rectangle ||
                           pixel_options_.shape == core::PixelSelectionShape::ellipse ||
                           pixel_options_.shape == core::PixelSelectionShape::polygon;
  auto world = current_projection().view_to_world({view.x(), view.y()});
  if (shape_snaps && !edit.transform && (phase == 0 || edit.dragging || pixel_options_.shape == core::PixelSelectionShape::polygon))
    world = snap_pixel_selection_point(world, phase == 0 && edit.points.empty());
  const auto point = core::transform_point(edit.from_world, world);
  if (edit.transform) {
    if (phase == 0) {
      edit.handle = -1;
      const auto handles = pixel_transform_handles();
      for (std::size_t i = 0; i < handles.size(); ++i) {
        const auto p = current_projection().world_to_view(handles[i]);
        if (std::hypot(p.x - view.x(), p.y - view.y()) <= 9) { edit.handle = static_cast<int>(i); break; }
      }
      edit.press = point; edit.press_matrix = edit.matrix; edit.dragging = true;
      grabMouse();
    } else if ((phase == 1 || phase == 2) && edit.dragging) {
      move_pixel_transform(point, mods);
      if (phase == 2) { edit.dragging = false; releaseMouse(); if (edit.auto_apply) finish_pixel_edit(true); }
    }
    pixel_overlay_dirty_=true; return true;
  }
  const auto shape = pixel_options_.shape;
  if (phase == 0) {
    if (edit.points.empty()) {
      edit.combine = mods.testFlag(Qt::ShiftModifier) ? (mods.testFlag(Qt::AltModifier) ? core::PixelSelectionCombine::intersect : core::PixelSelectionCombine::add) :
          mods.testFlag(Qt::AltModifier) ? core::PixelSelectionCombine::subtract : pixel_options_.combine;
      // Quick Select: once something is selected, unmodified
      // strokes add to it; Alt subtracts.
      if (shape == core::PixelSelectionShape::paint && edit.combine == core::PixelSelectionCombine::replace &&
          !edit.original.empty())
        edit.combine = core::PixelSelectionCombine::add;
      edit.press = point;
    }
    edit.dragging = true;
    if (shape == core::PixelSelectionShape::polygon) {
      if (edit.points.size() >= 3) {
        const auto first = current_projection().world_to_view(core::transform_point(edit.to_world, edit.points.front()));
        if (std::hypot(first.x - view.x(), first.y - view.y()) < 7) {
          edit.commit = edit.released = true; request_pixel_selection(); return true;
        }
      }
      edit.points.push_back(point); pixel_overlay_dirty_=true; return true;
    }
    edit.points = {point};
    if (shape == core::PixelSelectionShape::rectangle || shape == core::PixelSelectionShape::ellipse) edit.points.push_back(point);
    edit.press_view = view;
    edit.past_click_tolerance = false;
    edit.shift_from_press = mods.testFlag(Qt::ShiftModifier);
    edit.alt_from_press = mods.testFlag(Qt::AltModifier);
    grabMouse();
    if (shape == core::PixelSelectionShape::color) {
      // Shift-click right after a sampled Color Select adds a sample to it, so a
      // retune moves every sample's region together (Sampled Colors).
      const auto& recipe = pixel_recipe_;
      if (edit.combine == core::PixelSelectionCombine::add && recipe && recipe->edit.ran.shape == shape &&
          pixel_options_.color_range == core::PixelColorRange::sampled && recipe->edit.source.id == edit.source.id &&
          recipe->edit.source.tiles == edit.source.tiles && recipe->edit.points.size() < 64 && edit.original == recipe->result) {
        edit.original = recipe->edit.original;
        edit.combine = recipe->edit.combine;
        edit.points = recipe->edit.points;
        edit.points.push_back(point);
        edit.distances = recipe->edit.distances;
        edit.distance_samples = recipe->edit.distance_samples;
      }
      // Dragging sideways sets Tolerance, previewed live; the release applies.
      edit.tolerance_drag = true;
      edit.press_tolerance = pixel_options_.tolerance;
      request_pixel_selection();
      if (!pixel_edit_) return true;
    }
    if (shape == core::PixelSelectionShape::paint) {
      request_pixel_selection();  // live from the first dab
      // A failed request ends the edit, so `edit` no longer exists.
      if (!pixel_edit_) return true;
    }
  }
  if (phase == 3 && shape == core::PixelSelectionShape::polygon) {
    if (edit.points.size() >= 3) { edit.commit = edit.released = true; request_pixel_selection(); }
    return true;
  }
  if (shape == core::PixelSelectionShape::polygon) { pixel_overlay_dirty_=true; return true; }
  if (!edit.dragging) return true;
  if (!mods.testFlag(Qt::ShiftModifier)) edit.shift_from_press = false;
  if (!mods.testFlag(Qt::AltModifier)) edit.alt_from_press = false;
  if (is_drag_marquee(shape) && !edit.past_click_tolerance) {
    const double moved = std::max(std::abs(view.x() - edit.press_view.x()),
                                  std::abs(view.y() - edit.press_view.y()));
    edit.past_click_tolerance = moved >= kMarqueeClickTolerance;
  }
  if (is_drag_marquee(shape) && !edit.past_click_tolerance) {
    // Still a click: show no marquee. Released here, Replace deselects through
    // the empty shape; Add, Subtract and Intersect leave the selection alone.
    edit.points = {edit.press};
    if (shape != core::PixelSelectionShape::lasso) edit.points.push_back(edit.press);
    if (phase != 2) {
      pixel_overlay_dirty_ = true;
      return true;
    }
    if (edit.combine != core::PixelSelectionCombine::replace) {
      finish_pixel_edit(false);
      pixel_overlay_dirty_ = true;
      return true;
    }
  } else if (shape == core::PixelSelectionShape::rectangle || shape == core::PixelSelectionShape::ellipse) {
    // Combine rules: Shift/Alt held at the press set the combine mode. Pressed
    // during the drag, Shift constrains to a square or circle and Alt draws from
    // the press point as the center.
    const bool constrain = mods.testFlag(Qt::ShiftModifier) && !edit.shift_from_press;
    const bool from_center = mods.testFlag(Qt::AltModifier) && !edit.alt_from_press;
    auto end = point;
    if (constrain) {
      const auto size = std::max(std::abs(end.x - edit.press.x), std::abs(end.y - edit.press.y));
      end = {edit.press.x + std::copysign(size, end.x - edit.press.x), edit.press.y + std::copysign(size, end.y - edit.press.y)};
    }
    const core::Point start = from_center
        ? core::Point{2 * edit.press.x - end.x, 2 * edit.press.y - end.y}
        : edit.press;
    edit.points = {start, end};
  } else if (shape == core::PixelSelectionShape::lasso) {
    if (std::hypot(point.x - edit.points.back().x, point.y - edit.points.back().y) >= .5 && edit.points.size() < 65536)
      edit.points.push_back(point);
  } else if (shape == core::PixelSelectionShape::color && edit.tolerance_drag) {
    // Right raises Tolerance, left lowers it: a quarter percent per view pixel.
    if (!edit.past_click_tolerance)
      edit.past_click_tolerance = std::abs(view.x() - edit.press_view.x()) >= kMarqueeClickTolerance;
    if (edit.past_click_tolerance) {
      // Whole percents, as the bar shows them.
      const double moved = edit.press_tolerance + (view.x() - edit.press_view.x()) * .0025;
      const double tolerance = std::clamp(std::round(moved * 100) / 100, 0.0, 1.0);
      if (std::abs(tolerance - pixel_options_.tolerance) >= .001) {
        pixel_options_.tolerance = tolerance;
        request_pixel_selection();
        if (!pixel_edit_) return true;
      }
    }
  } else if (shape == core::PixelSelectionShape::paint) {
    // Quick Select keeps the stroke itself; the graph cut grows it to edges.
    if (std::hypot(point.x - edit.points.back().x, point.y - edit.points.back().y) >= 1 && edit.points.size() < 16384) {
      edit.points.push_back(point);
      request_pixel_selection();
      if (!pixel_edit_) return true;
    }
  }
  if (phase == 2) {
    if (active_snap_) {
      active_snap_.reset();
      update_overlays();
    }
    edit.dragging = false; edit.released = edit.commit = true;
    if (QWidget::mouseGrabber() == this) releaseMouse();
    const bool dragged_tolerance = edit.tolerance_drag && edit.past_click_tolerance;
    request_pixel_selection();  // may end the edit
    // A Tolerance drag changed a bar setting.
    if (dragged_tolerance) changed_();
    pixel_overlay_dirty_ = true;
    return true;
  }
  pixel_overlay_dirty_=true; return true;
}

core::Point ProductCanvas::snap_pixel_selection_point(core::Point world, bool rebuild) {
  const bool shown = active_snap_.has_value();
  active_snap_.reset();
  if (snap_preferences_.enabled) {
    if (rebuild) snapping_.rebuild(editor_.session.displayed_document(), editor_.frame.scene());
    const auto projection = current_projection();
    core::SnapQuery query;
    query.moving_world = world;
    query.world_to_view_scale = projection.scale;
    query.toolkit_scale = devicePixelRatioF();
    query.grid_size = snap_preferences_.grid_size;
    query.enabled_classes = core::enabled_snap_classes(snap_preferences_);
    if (query.enabled_classes != 0) active_snap_ = perspective_snap(query);
  }
  if (shown || active_snap_) update_overlays();
  return active_snap_ ? active_snap_->snapped_world : world;
}

bool ProductCanvas::pixel_selection_key(QKeyEvent* event) {
  if (editor_.session.text_edit()) return false;
  const auto key = event->key();
  // Return in a bar field (Edge Radius, Feather…) commits only that field. Qt
  // passes the field's ignored key on to its parents, and the window forwards it
  // here once the field is read-only again; it must not apply the selection.
  if ((key == Qt::Key_Return || key == Qt::Key_Enter) && field_has_focus()) return false;
  if (splat_point_key(event)) return true;
  const auto mods = event->modifiers();
  const bool ctrl = mods.testFlag(Qt::ControlModifier), shift = mods.testFlag(Qt::ShiftModifier);
  if (!pixel_selection_tool_active_ && !pixel_move_active() && !pixel_transform_active()) {
    // The selection is document-wide, so Ctrl+D deselects whatever is targeted.
    const bool deselect = ctrl && !shift && key == Qt::Key_D && editor_.paint_layers.pixel_selection_state().active;
    const auto target=editor_.paint_layers.pixel_selection_target();
    if (!deselect && (!target || !editor_.paint_layers.pixel_selection_for(*target) || !ctrl ||
        (key!=Qt::Key_D && key!=Qt::Key_A && key!=Qt::Key_T && !(shift && key==Qt::Key_I)))) return false;
  }
  const bool handled = key == Qt::Key_Escape || key == Qt::Key_Return || key == Qt::Key_Enter ||
      key == Qt::Key_Delete || key == Qt::Key_Backspace || key == Qt::Key_BracketLeft || key == Qt::Key_BracketRight ||
      (key >= Qt::Key_Left && key <= Qt::Key_Down) ||
      (ctrl && (key == Qt::Key_A || key == Qt::Key_D || key == Qt::Key_T || (shift && key == Qt::Key_I))) ||
      (pixel_edit_ && (event->matches(QKeySequence::Undo) || event->matches(QKeySequence::Redo)));
  if (!handled) return false;
  event->accept();
  if (event->type() == QEvent::ShortcutOverride) return true;
  if (refine_ && refine_edge_key(key)) return true;
  if (key == Qt::Key_Escape && content_fill_ && !pixel_edit_) { cancel_content_fill(); return true; }
  if (key == Qt::Key_Escape || event->matches(QKeySequence::Undo) || event->matches(QKeySequence::Redo)) { finish_pixel_edit(false); return true; }
  if (pixel_edit_ && !pixel_edit_->transform && smart_selection_key(key)) return true;
  if (key == Qt::Key_Return || key == Qt::Key_Enter) {
    if (pixel_edit_ && !pixel_edit_->transform && !pixel_edit_->released) {
      if (pixel_edit_->points.size() >= 3) { pixel_edit_->commit = true; request_pixel_selection(); }
    } else finish_pixel_edit(true);
    return true;
  }
  if (key == Qt::Key_Backspace && pixel_edit_ && !pixel_edit_->transform && pixel_options_.shape == core::PixelSelectionShape::polygon) {
    if (!pixel_edit_->points.empty()) pixel_edit_->points.pop_back();
    submit_scene(); return true;
  }
  if (key == Qt::Key_Delete || key == Qt::Key_Backspace) { pixel_selection_command("delete"); return true; }
  if (ctrl && key == Qt::Key_A) pixel_selection_command("all");
  else if (ctrl && key == Qt::Key_D) pixel_selection_command(shift ? "reselect" : "none");
  else if (ctrl && key == Qt::Key_I) pixel_selection_command("invert");
  else if (ctrl && key == Qt::Key_T) begin_pixel_transform(!shift);
  else if (key == Qt::Key_BracketLeft || key == Qt::Key_BracketRight) {
    pixel_options_.diameter = std::clamp(pixel_options_.diameter * (key == Qt::Key_BracketLeft ? .8 : 1.25), 1.0, 2048.0); changed_();
  } else if (key >= Qt::Key_Left && key <= Qt::Key_Down) {
    const bool finish = !pixel_transform_active();
    if (finish) begin_pixel_transform(pixel_move_active() || ctrl);
    if (pixel_edit_ && pixel_edit_->transform) {
      const double step = shift ? 10 : 1;
      pixel_edit_->matrix.tx += key == Qt::Key_Left ? -step : key == Qt::Key_Right ? step : 0;
      pixel_edit_->matrix.ty += key == Qt::Key_Up ? -step : key == Qt::Key_Down ? step : 0;
      pixel_edit_->preview_pending = true;
      pixel_overlay_dirty_ = true;
      if (finish) finish_pixel_edit(true);
    }
  }
  return true;
}

bool ProductCanvas::pixel_marquee_modifier_key(QKeyEvent* event, bool pressed) {
  const auto key = event->key();
  if (key != Qt::Key_Shift && key != Qt::Key_Alt) return false;
  if (!pixel_edit_ || pixel_edit_->transform || !pixel_edit_->dragging || pixel_edit_->commit || !pointer_view_)
    return false;
  const auto shape = pixel_options_.shape;
  if (shape != core::PixelSelectionShape::rectangle && shape != core::PixelSelectionShape::ellipse) return false;
  if (!event->isAutoRepeat()) {
    // Releases may still report the released key, so set its flag explicitly.
    auto mods = event->modifiers();
    mods.setFlag(key == Qt::Key_Shift ? Qt::ShiftModifier : Qt::AltModifier, pressed);
    pixel_selection_pointer(*pointer_view_, mods, 1);
  }
  event->accept();
  return true;
}
} // namespace vecto::ui::windows
