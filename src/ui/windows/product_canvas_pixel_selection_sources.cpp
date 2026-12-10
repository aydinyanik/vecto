// Pixel Select beyond the gesture (docs/features/painting-and-animation.md):
// the Sample setting, live retune of the last selection, Selection from Field
// and Make Path.
#include "product_canvas.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "../../application/pixel_selection_field.hpp"

namespace vecto::ui::windows {
namespace {
using core::PixelSelectionShape;

// Whether changing `before` to `after` reruns a selection made in `shape`.
bool retunes(PixelSelectionShape shape, const PixelSelectionOptions& before, const PixelSelectionOptions& after) {
  if (before.feather != after.feather) return true;
  switch (shape) {
    case PixelSelectionShape::color:
      return before.tolerance != after.tolerance || before.falloff != after.falloff || before.contiguous != after.contiguous ||
             before.color_range != after.color_range || before.antialias != after.antialias || before.sample != after.sample;
    case PixelSelectionShape::paint: return before.diameter != after.diameter || before.sample != after.sample;
    case PixelSelectionShape::object: return before.sample != after.sample;
    case PixelSelectionShape::rectangle:
    case PixelSelectionShape::ellipse:
    case PixelSelectionShape::lasso:
    case PixelSelectionShape::polygon:
    case PixelSelectionShape::magnetic: return before.antialias != after.antialias;
  }
  return false;
}
}  // namespace

std::shared_ptr<const application::SampledPixels> ProductCanvas::pixel_selection_sample(const core::Uuid& target,
                                                                                      core::PixelRect domain) {
  if (pixel_options_.sample == FillSample::current) return nullptr;
  auto sources = sample_sources(target, pixel_options_.sample);
  if (sources.sample == FillSample::current) return nullptr;
  const auto* layer = editor_.session.document().raster.find_paint_layer(target);
  const auto world = editor_.session.displayed_document().world_matrix(target);
  const auto inverse = world ? core::inverse(*world) : std::nullopt;
  if (!layer || !inverse) return nullptr;
  const auto d = layer->density;
  const auto to_pixel = core::compose({d, 0, 0, d, 0, 0}, *inverse);
  const auto frame = editor_.timeline.current_frame();
  if (pixel_sample_ && pixel_sample_->target == target && pixel_sample_->frame == frame &&
      pixel_sample_->sample == sources.sample && pixel_sample_->to_pixel == to_pixel && pixel_sample_->domain == domain &&
      pixel_sample_->signature == sources.signature)
    return pixel_sample_->pixels;
  auto pixels = std::make_shared<const application::SampledPixels>(sample_backdrop(sources, to_pixel), domain);
  pixel_sample_ = PixelSampleCache{target, frame, sources.sample, to_pixel, domain, std::move(sources.signature), pixels};
  return pixels;
}

bool ProductCanvas::retune_pixel_selection() {
  if (!pixel_recipe_ || pixel_edit_ || refine_ || quick_mask_) return false;
  const auto& recipe = *pixel_recipe_;
  const auto shape = recipe.edit.ran.shape;
  if (pixel_options_.shape != shape || !retunes(shape, recipe.edit.ran, pixel_options_)) return false;
  // The selection must still be what the gesture made, on the same pixels.
  const auto target = editor_.paint_layers.pixel_selection_target();
  const auto& state = editor_.paint_layers.pixel_selection_state();
  const auto* layer = target ? editor_.session.document().raster.find_paint_layer(*target) : nullptr;
  if (!layer || *target != recipe.edit.source.id || layer->tiles != recipe.edit.source.tiles || !state.active ||
      state.layer != *target || !(state.mask == recipe.result) || editor_.session.transaction_active() ||
      editor_.session.document_session_generation() != recipe.edit.document_session ||
      editor_.timeline.current_frame() != recipe.edit.frame) {
    pixel_recipe_.reset();
    return false;
  }
  auto edit = recipe.edit;
  edit.commit = edit.released = edit.retune = true;
  edit.dragging = edit.refining = edit.tolerance_drag = false;
  if (pixel_options_.sample != edit.ran.sample) {
    try {
      edit.sample = pixel_selection_sample(*target, edit.domain);
    } catch (const std::exception& error) {
      failed_(QString::fromUtf8(error.what()));
      return true;
    }
    edit.distances.reset();
  }
  pixel_edit_ = std::move(edit);
  request_pixel_selection();
  return true;
}

void ProductCanvas::select_from_field(const core::Uuid& field) {
  if (pixel_transform_active()) {
    status_changed_(QStringLiteral("Apply or cancel the pixel transform first"));
    return;
  }
  end_refine_edge(false);
  finish_pixel_edit(pixel_edit_ && pixel_edit_->refining);
  if (!pixel_selection_tool_active_) activate_pixel_selection_tool();
  if (!prepare_pixel_edit()) return;
  application::FieldSelectionRequest request;
  try {
    request = application::capture_field_selection(editor_, field, pixel_edit_->source.id);
  } catch (const std::exception& error) {
    finish_pixel_edit(false);
    failed_(QString::fromUtf8(error.what()));
    return;
  }
  pixel_edit_->combine = pixel_options_.combine;
  pixel_edit_->commit = pixel_edit_->released = true;
  const auto edit = *pixel_edit_;
  const auto feather = pixel_options_.feather;
  status_changed_(QStringLiteral("Selecting from the Field…"));
  pixel_job_.request([edit, feather, request = std::move(request)](std::stop_token stop) {
    auto mask = application::field_selection_mask(request, stop);
    if (feather) mask = core::refine_pixel_selection(mask, core::PixelSelectionRefine::feather, feather, {}, stop);
    application::PixelSelectionResult result;
    result.mask = core::combine_pixel_selection(edit.original, mask, edit.combine, stop);
    return result;
  });
}

void ProductCanvas::make_path_from_selection(double tolerance) {
  if (pixel_transform_active()) {
    status_changed_(QStringLiteral("Apply or cancel the pixel transform first"));
    return;
  }
  end_refine_edge(false);
  finish_pixel_edit(pixel_edit_ && pixel_edit_->refining);
  const auto target = editor_.paint_layers.pixel_selection_target();
  if (!target || !editor_.paint_layers.pixel_selection_for(*target)) {
    status_changed_(QStringLiteral("Make Path needs a pixel selection on the selected Paint Layer"));
    return;
  }
  const auto result = editor_.paint_layers.make_path_from_selection(*target, tolerance);
  if (!result.ok) failed_(QString::fromStdString(result.message));
  update_overlays();
  submit_scene();
  changed_();
}

bool ProductCanvas::save_pixel_selection(const QString& name) {
  if (pixel_transform_active()) {
    status_changed_(QStringLiteral("Apply or cancel the pixel transform first"));
    return false;
  }
  end_refine_edge(false);
  finish_pixel_edit(pixel_edit_ && pixel_edit_->refining);
  const auto result = editor_.paint_layers.save_pixel_selection(name.toStdString());
  if (!result.ok) {
    failed_(QString::fromStdString(result.message));
    return false;
  }
  status_changed_(QStringLiteral("Saved the selection as \"%1\"").arg(name.trimmed()));
  changed_();
  return true;
}

bool ProductCanvas::load_saved_pixel_selection(const QString& saved, core::PixelSelectionCombine combine,
                                               bool invert) {
  if (pixel_transform_active()) {
    status_changed_(QStringLiteral("Apply or cancel the pixel transform first"));
    return false;
  }
  end_refine_edge(false);
  finish_pixel_edit(pixel_edit_ && pixel_edit_->refining);
  const auto result = editor_.paint_layers.load_saved_pixel_selection(saved.toStdString(), combine, invert);
  if (!result.ok) failed_(QString::fromStdString(result.message));
  update_overlays();
  changed_();
  return result.ok;
}

bool ProductCanvas::delete_saved_pixel_selection(const QString& saved) {
  const auto result = editor_.paint_layers.delete_saved_pixel_selection(saved.toStdString());
  if (!result.ok) failed_(QString::fromStdString(result.message));
  changed_();
  return result.ok;
}

}  // namespace vecto::ui::windows
