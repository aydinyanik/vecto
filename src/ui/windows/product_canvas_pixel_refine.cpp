// Pixel Select's inline Refine Edge session (docs/features/painting-and-animation.md).
#include "product_canvas.hpp"

#include "../system_cursor.hpp"
#include "../../renderer/skia_selection_matte.hpp"
#include "paint_field_brush.hpp"
#include "vecto/application/refine_edge.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

namespace vecto::ui::windows {
namespace {

void notify_bar() {
  if (paint_field_brush_changed()) paint_field_brush_changed()();
}

}  // namespace

core::RefineEdgeMatteSolver ProductCanvas::refine_edge_solver() {
  static const auto solver = renderer::refine_edge_matte_solver();
  return solver;
}

bool ProductCanvas::begin_refine_edge() {
  if (refine_) return true;
  if (pixel_transform_active()) {
    status_changed_(QStringLiteral("Apply or cancel the pixel transform first"));
    return false;
  }
  // An Object selection that is shown but not applied yet is applied first (after
  // its running prompt), then refined.
  if (object_selection_pending()) {
    pixel_selection_command(QStringLiteral("refine"));
    return refine_.has_value() || pixel_pending_command_.has_value();
  }
  finish_pixel_edit(false);
  const auto target = editor_.paint_layers.pixel_selection_target();
  const auto* mask = target ? editor_.paint_layers.pixel_selection_for(*target) : nullptr;
  const auto* layer = target ? editor_.session.document().raster.find_paint_layer(*target) : nullptr;
  const auto to_world = target ? editor_.paint_layers.paint_pixels_to_world(*target) : std::nullopt;
  const auto from_world = to_world ? core::inverse(*to_world) : std::nullopt;
  if (!mask || !layer || !from_world) {
    status_changed_(QStringLiteral("Refine Edge needs a pixel selection on the selected Paint Layer"));
    return false;
  }
  if (!pixel_selection_tool_active_) activate_pixel_selection_tool();
  RefineSession session;
  session.source = *layer;
  session.original = *mask;
  try {
    session.domain = editor_.paint_layers.pixel_selection_domain(*target);
  } catch (const std::exception& error) {
    failed_(QString::fromUtf8(error.what()));
    return false;
  }
  session.from_world = *from_world;
  session.document_session = editor_.session.document_session_generation();
  session.frame = editor_.timeline.current_frame();
  refine_ = std::move(session);
  pixel_preview_.reset();
  status_changed_(QStringLiteral("Refine Edge — paint hair or fur edges to refine them, Alt-paint restores the "
                                 "selection, Enter applies, Esc cancels"));
  request_refine_edge();
  notify_bar();
  update_overlays();
  changed_();
  return true;
}

void ProductCanvas::end_refine_edge(bool apply) {
  if (!refine_) return;
  if (apply) {
    // Apply always runs one job for the chosen output; it commits when ready.
    refine_->applying = true;
    refine_->painting = false;
    refine_job_.cancel();
    refine_request_pending_ = false;
    status_changed_(QStringLiteral("Applying Refine Edge…"));
    request_refine_edge();
    return;
  }
  refine_job_.cancel();
  refine_request_pending_ = false;
  refine_.reset();
  pixel_preview_.reset();
  if (QWidget::mouseGrabber() == this) releaseMouse();
  notify_bar();
  update_overlays();
  submit_scene();
  changed_();
}

void ProductCanvas::set_refine_edge_settings(core::RefineEdgeSettings settings) {
  settings.radius = std::clamp(settings.radius, 0.0, core::kRefineEdgeMaximumRadius);
  settings.smooth = std::clamp(settings.smooth, 0.0, core::kRefineEdgeMaximumSmooth);
  settings.feather = std::clamp(settings.feather, 0.0, core::kRefineEdgeMaximumFeather);
  settings.contrast = std::clamp(settings.contrast, 0.0, 1.0);
  settings.shift_edge = std::clamp(settings.shift_edge, -1.0, 1.0);
  settings.decontaminate = std::clamp(settings.decontaminate, 0.0, 1.0);
  if (settings == refine_settings_) return;
  refine_settings_ = settings;
  if (refine_ && !refine_->applying) request_refine_edge();
}

void ProductCanvas::request_refine_edge() {
  if (!refine_) return;
  if (refine_job_.busy() && !refine_->applying) {
    refine_request_pending_ = true;
    return;
  }
  application::RefineEdgeInput input;
  input.layer = refine_->source;
  input.selection = refine_->original;
  input.add = refine_->add;
  input.erase = refine_->erase;
  input.layer_domain = refine_->domain;
  input.settings = refine_settings_;
  input.output = refine_->applying ? refine_output_ : core::RefineEdgeOutput::selection;
  const auto stroke = refine_->painting ? refine_->stroke : std::vector<core::Point>{};
  const bool erasing = refine_->erasing;
  const double radius = pixel_options_.diameter / 2;
  refine_job_.request([input = std::move(input), stroke, erasing, radius](std::stop_token stop) mutable {
    // The stroke in progress joins the brush masks for this solve only.
    if (!stroke.empty()) {
      auto& target = erasing ? input.erase : input.add;
      target = core::combine_pixel_selection(target, core::brush_stroke_pixel_mask(stroke, radius, stop),
                                             core::PixelSelectionCombine::add, stop);
    }
    auto outcome = application::refine_edge(input, refine_edge_solver(), stop);
    application::PixelSelectionResult result;
    result.mask = std::move(outcome.mask);
    result.tiles = std::move(outcome.pixels);
    result.field = std::move(outcome.field);
    return result;
  });
}

void ProductCanvas::tick_refine_edge() {
  if (!refine_) return;
  const auto& session = *refine_;
  const auto* layer = editor_.session.document().raster.find_paint_layer(session.source.id);
  if (editor_.session.document_session_generation() != session.document_session ||
      editor_.timeline.current_frame() != session.frame || editor_.paint_layers.pixel_selection_target() != session.source.id ||
      !layer || layer->tiles != session.source.tiles) {
    status_changed_(QStringLiteral("Refine Edge canceled: the layer changed"));
    end_refine_edge(false);
    return;
  }
  auto result = refine_job_.poll();
  if (!result) return;
  if (!result->error.empty()) {
    const auto message = QString::fromStdString(result->error);
    const bool applying = refine_->applying;
    if (applying) end_refine_edge(false);
    failed_(message);
    return;
  }
  if (refine_->applying) {
    commit_refine_edge(std::move(*result));
    return;
  }
  pixel_preview_ = std::move(result->mask);
  pixel_overlay_dirty_ = true;
  if (std::exchange(refine_request_pending_, false)) request_refine_edge();
}

void ProductCanvas::commit_refine_edge(application::PixelSelectionResult result) {
  const auto layer = refine_->source.id;
  const auto output = refine_output_;
  refine_.reset();
  pixel_preview_.reset();
  core::ActionResult action{true, {}};
  switch (output) {
    case core::RefineEdgeOutput::selection:
      action = editor_.paint_layers.set_pixel_selection(layer, std::move(result.mask), "Refine Edge");
      break;
    case core::RefineEdgeOutput::paint_layer:
      action = editor_.paint_layers.add_refined_layer(layer, result.tiles ? std::move(*result.tiles) : core::PaintTileMap{});
      break;
    case core::RefineEdgeOutput::mask:
    case core::RefineEdgeOutput::paint_field:
      action = editor_.paint_layers.add_selection_field(layer, result.field ? std::move(*result.field) : core::PaintFieldGrid{},
                                                        output == core::RefineEdgeOutput::mask);
      break;
  }
  if (!action.ok) failed_(QString::fromStdString(action.message));
  else status_changed_(QStringLiteral("Refine Edge applied"));
  notify_bar();
  update_overlays();
  submit_scene();
  changed_();
}

bool ProductCanvas::refine_edge_pointer(QPointF view, Qt::KeyboardModifiers mods, int phase) {
  auto& session = *refine_;
  pixel_overlay_dirty_ = true;
  if (session.applying) return true;
  setCursor(system_cursor(Qt::CrossCursor));
  const auto point = core::transform_point(session.from_world, current_projection().view_to_world({view.x(), view.y()}));
  if (phase == 0) {
    session.painting = true;
    session.erasing = mods.testFlag(Qt::AltModifier);
    session.stroke = {point};
    grabMouse();
  } else if (phase == 1 && session.painting) {
    session.stroke.push_back(point);
  } else if (phase == 2 && session.painting) {
    session.stroke.push_back(point);
    // Fold the finished stroke into the brush masks; each segment touches only its box.
    try {
      auto& target = session.erasing ? session.erase : session.add;
      target = core::combine_pixel_selection(target, core::brush_stroke_pixel_mask(session.stroke, pixel_options_.diameter / 2),
                                             core::PixelSelectionCombine::add);
    } catch (const std::exception& error) {
      failed_(QString::fromUtf8(error.what()));
    }
    session.painting = false;
    session.stroke.clear();
    if (QWidget::mouseGrabber() == this) releaseMouse();
  } else {
    return true;
  }
  request_refine_edge();
  return true;
}

bool ProductCanvas::refine_edge_key(int key) {
  if (key == Qt::Key_Escape) {
    end_refine_edge(false);
    return true;
  }
  if (key == Qt::Key_Return || key == Qt::Key_Enter) {
    end_refine_edge(true);
    return true;
  }
  return false;
}

}  // namespace vecto::ui::windows
