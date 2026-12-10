#include "product_canvas.hpp"
#include "object_context_menu.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/session_commands.hpp"

// Content-Aware Fill (Pixel Select context bar): the layer and selection are
// snapshotted, the fill runs on its own worker, and the result commits only if
// neither changed meanwhile.
namespace vecto::ui::windows {
void ProductCanvas::content_aware_fill(const core::ContentFillOptions& options) {
  content_fill_options_ = options;
  if (content_fill_) { status_changed_(QStringLiteral("Content-Aware Fill is already running")); return; }
  finish_pixel_edit(false);
  const auto target = editor_.paint_layers.pixel_selection_target();
  const auto* mask = target ? editor_.paint_layers.pixel_selection_for(*target) : nullptr;
  if (!target || !mask || mask->empty()) { failed_(QStringLiteral("Select pixels on an unlocked Paint Layer first")); return; }
  if (editor_.session.transaction_active()) { failed_(QStringLiteral("Finish the current edit first")); return; }
  const auto* layer = editor_.session.document().raster.find_paint_layer(*target);
  if (!layer) return;
  if (layer->indexed) {
    failed_(QStringLiteral("Content-Aware Fill works on color pixels; convert the Indexed Color layer back first"));
    return;
  }
  const auto window = core::content_fill_window(*mask, editor_.paint_layers.pixel_selection_domain(*target), options.patch_size);
  if (window.empty()) {
    failed_(QStringLiteral("Content-Aware Fill: the selection is outside the artboard or too large"));
    return;
  }
  std::optional<core::ContentFillImage> sampled;
  if (options.sample_all_layers) {
    core::ContentFillImage image;
    if (const auto result = windows::sample_visible_pixels(editor_, *target, window, image); !result.ok) {
      failed_(QString::fromStdString(result.message));
      return;
    }
    sampled = std::move(image);
  }
  if (!pixel_selection_tool_active_ && !pixel_move_active()) activate_pixel_selection_tool();
  const bool new_layer = options.output == core::ContentFillOutput::new_layer;
  content_fill_ = ContentFill{*target, layer->tiles, *mask, editor_.session.document_session_generation(), new_layer, {}};
  content_fill_job_.request([source = *layer, selection = *mask, window, options, sampled](std::stop_token stop) {
    const auto image = sampled ? *sampled : core::paint_layer_window(source, window);
    const auto filled = core::content_aware_fill(image, selection, options, stop);
    auto tiles = options.output == core::ContentFillOutput::new_layer
        ? core::content_fill_patch(filled, selection, source.format, stop)
        : core::content_fill_in_place(source, filled, selection, stop);
    return application::PixelSelectionResult{selection, std::move(tiles), {}, {}, {}};
  });
  status_changed_(QStringLiteral("Content-Aware Fill… Escape cancels"));
  changed_();
}

void ProductCanvas::cancel_content_fill() {
  if (!content_fill_) return;
  content_fill_job_.cancel();
  content_fill_.reset();
  status_changed_(QStringLiteral("Content-Aware Fill canceled"));
  changed_();
}

void ProductCanvas::poll_content_fill() {
  if (!content_fill_) return;
  if (!content_fill_->ready) {
    auto result = content_fill_job_.poll();
    if (!result) return;
    if (!result->error.empty()) {
      content_fill_.reset();
      failed_(QString::fromStdString(result->error));
      changed_();
      return;
    }
    content_fill_->ready = std::move(result->tiles);
  }
  // A finished fill waits for an edit in progress to end.
  if (editor_.session.transaction_active()) return;
  auto fill = std::move(*content_fill_);
  content_fill_.reset();
  const auto* layer = editor_.session.document().raster.find_paint_layer(fill.layer);
  const auto* mask = editor_.paint_layers.pixel_selection_for(fill.layer);
  if (editor_.session.document_session_generation() != fill.document_session || !layer || !fill.ready ||
      !core::same_paint_tiles(layer->tiles, fill.tiles) || !mask || !(*mask == fill.mask)) {
    failed_(QStringLiteral("Content-Aware Fill was discarded: the layer or selection changed while it ran"));
    changed_();
    return;
  }
  const auto result = editor_.paint_layers.apply_content_fill(fill.layer, std::move(*fill.ready), fill.new_layer);
  if (!result.ok) failed_(QString::fromStdString(result.message));
  else status_changed_(fill.new_layer ? QStringLiteral("Content-Aware Fill added a layer above") : QStringLiteral("Content-Aware Fill applied"));
  update_overlays(); submit_scene(); changed_();
}
}  // namespace vecto::ui::windows
