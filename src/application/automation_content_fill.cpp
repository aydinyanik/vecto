#include "automation_command_scope.hpp"
#include "vecto/core/automation_paint.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/paint_layer_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <cmath>
#include <unordered_set>

// API-037 (docs/slices/API-037-content-fill-rasterize.md): Content-Aware Fill over an explicit layer's active pixel
// selection, mirroring the canvas (src/ui/windows/product_canvas_content_fill.cpp): snapshot on the editor thread,
// synthesis on a worker, commit only while the layer pixels and the selection are unchanged.
namespace vecto::core {
namespace {
LifecycleRefusal inapplicable(std::string message) { return {"not_applicable", std::move(message)}; }
}  // namespace

ContentFillTiles run_content_fill(const ContentFillPlan& plan, std::stop_token stop) {
  const auto image = plan.sampled ? *plan.sampled : paint_layer_window(plan.source, plan.window);
  const auto filled = content_aware_fill(image, plan.mask, plan.options, stop);
  return {plan.options.output == ContentFillOutput::new_layer
              ? content_fill_patch(filled, plan.mask, plan.source.format, stop)
              : content_fill_in_place(plan.source, filled, plan.mask, stop)};
}

ContentFillPlan AutomationCommands::plan_content_fill(const AutomationState& expected, const ContentFillRequest& request,
                                                      const PaintSampler* sampler) {
  auto& session = editor_.session_;
  ContentFillPlan plan;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    plan.refusal = std::move(refusal);
    plan.state = state();
    return plan;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  const auto& options = request.options;
  if (options.patch_size < kMinimumContentFillPatch || options.patch_size > kMaximumContentFillPatch ||
      options.patch_size % 2 == 0)
    return finish(LifecycleRefusal{"out_of_range", "patch_size is an odd number of pixels from 5 to 21"});
  if (!std::isfinite(options.structure) || options.structure < 0 || options.structure > 1)
    return finish(LifecycleRefusal{"out_of_range", "structure is 0-1"});
  const auto& document = session.document;
  std::optional<Uuid> named;
  for (const auto& id : document.visible_order())
    if (id.text() == request.layer) { named = id; break; }
  if (!named) {
    plan.refused.push_back({request.layer, {}, "not_found"});
  } else {
    const auto* group = document.find_group(*named);
    if (!document.raster.find_paint_layer(*named) && !(group && group->drawing_sheet))
      plan.refused.push_back({request.layer, {}, "not_applicable"});
    else if (document.effective_lock(*named, LockScope::full_branch))
      plan.refused.push_back({request.layer, {}, "locked"});
  }
  if (!plan.refused.empty())
    return finish(LifecycleRefusal{"refused_targets", "The layer cannot be filled; nothing changed"});

  // The canvas fills the selected layer's pixel selection: the layer is the selection context for the lookup only.
  const auto caller = session.selection;
  session.selection.ordered = {*named};
  session.selection.primary = named;
  session.selection.range_anchor = named;
  session.selection.view_nodes.clear();
  const auto target = editor_.paint_layers.pixel_selection_target();
  session.selection = caller;
  if (!target) return finish(inapplicable("The layer is hidden or shows no Paint Layer"));
  const auto* mask = editor_.paint_layers.pixel_selection_for(*target);
  if (!mask || mask->empty())
    return finish(inapplicable("Select pixels on the layer first (paint select)"));
  const auto* layer = document.raster.find_paint_layer(*target);
  if (!layer) return finish(inapplicable("The layer shows no Paint Layer"));
  if (layer->indexed)
    return finish(inapplicable("Content-Aware Fill works on color pixels; convert the Indexed Color layer back first"));
  const auto window = content_fill_window(*mask, editor_.paint_layers.pixel_selection_domain(*target), options.patch_size);
  if (window.empty())
    return finish(inapplicable("Content-Aware Fill: the selection is outside the artboard or too large"));
  if (options.sample_all_layers) {
    if (!sampler || !sampler->rasterize)
      return finish(LifecycleRefusal{"operation_failed", "The output renderer is unavailable"});
    ContentFillImage image;
    if (const auto sampled = editor_.paint_layers.sample_visible_pixels(*target, window, sampler->rasterize, image);
        !sampled.ok)
      return finish(LifecycleRefusal{"operation_failed", sampled.message});
    plan.sampled = std::move(image);
  }
  plan.named = *named;
  plan.layer = *target;
  plan.source = *layer;
  plan.mask = *mask;
  plan.window = window;
  plan.options = options;
  plan.document_session = editor_.session.document_session_generation();
  return finish();
}

PaintEditReceipt AutomationCommands::commit_content_fill(const ContentFillPlan& plan, ContentFillTiles&& tiles) {
  auto& session = editor_.session_;
  PaintEditReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (!session.document_open) return finish(LifecycleRefusal{"document_closed", "No document is open"});
  if (busy()) return finish(LifecycleRefusal{"busy", "Finish the active edit, audition or transaction first"});
  const auto* layer = session.document.raster.find_paint_layer(plan.layer);
  const auto* mask = editor_.paint_layers.pixel_selection_for(plan.layer);
  if (editor_.session.document_session_generation() != plan.document_session || !layer ||
      !same_paint_tiles(layer->tiles, plan.source.tiles) || !mask || !(*mask == plan.mask) ||
      !session.document.object_of(plan.named))
    return finish(LifecycleRefusal{"stale_context",
                                   "Content-Aware Fill was discarded: the layer or selection changed while it ran"});
  std::unordered_set<Uuid> before;
  for (const auto& id : session.document.visible_order()) before.insert(id);
  AutomationCommandScope scope(editor_);
  scope.context({plan.named});
  const auto result = editor_.paint_layers.apply_content_fill(plan.layer, std::move(tiles.tiles),
                                                              plan.options.output == ContentFillOutput::new_layer);
  const auto outcome = scope.finish(result.ok);
  if (!result.ok) return finish(LifecycleRefusal{"operation_failed", result.message});
  for (const auto& id : session.document.visible_order())
    if (!before.contains(id)) receipt.created.push_back(id);
  receipt.layer = plan.layer;
  receipt.committed = true;
  receipt.history_recorded = outcome.recorded;
  receipt.label = outcome.label;
  receipt.message = result.message;
  receipt.selection = session.selection.ordered;
  return finish();
}

}  // namespace vecto::core
