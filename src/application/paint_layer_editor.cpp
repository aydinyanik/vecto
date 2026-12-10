#include "paint_indexed_edit.hpp"
#include "vecto/core/editor.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }
ActionResult success() { return {true, {}}; }
}  // namespace

ActionResult PaintLayerCommands::create_paint_layer(CreationMode mode) { return editor_.creation.create_node(NodeKind::paint_layer, mode); }

ActionResult PaintLayerCommands::begin_paint_layer_stroke(std::string label) {
  if (!editor_.session_.document_open || editor_.session_.transaction) return failure("Painting requires an idle, open document");
  // The stroke's raster worker draws it, so the frame keeps its quality: lowering it
  // would re-evaluate every unrelated layer and its FX on press and again on release.
  constexpr bool keep_quality = true;
  const bool has_paint_target = !editor_.drawing_layers.selected_drawing_layers().empty() ||
      std::ranges::any_of(editor_.session_.selection.ordered, [this](const Uuid& id) { return editor_.session_.document.raster.find_paint_layer(id) != nullptr; });
  if (has_paint_target) {
    if (!editor_.session_.selection.primary || editor_.session_.selection.ordered.size() != 1)
      return failure("Select one Paint Layer or Drawing Layer to paint");
    const auto started = editor_.session.begin_transaction(std::move(label), keep_quality);
    if (!started.ok) return started;
    const auto prepared = editor_.drawing_layers.prepare_drawing_paint(*editor_.session_.selection.primary);
    if (!prepared.ok) (void)editor_.session.cancel_transaction();
    return prepared;
  }
  // Reuse ordinary insertion semantics without creating a separate history entry
  // in this editor. Brush modifiers belong to the stroke, not hierarchy insertion.
  auto history_before = editor_.snapshot();
  Editor staged(editor_.session_.document);
  staged.session_.selection = editor_.session_.selection;
  staged.session_.active_artboard_id = editor_.session_.active_artboard_id;
  const auto result = staged.paint_layers.create_paint_layer();
  if (!result.ok) return result;
  editor_.session_.document = std::move(staged.session_.document);
  editor_.session_.selection = std::move(staged.session_.selection);
  const auto started = editor_.session.begin_transaction(std::move(label), keep_quality);
  if (!started.ok) {
    editor_.restore(history_before);
    return started;
  }
  editor_.session_.transaction->history_before = std::move(history_before);
  editor_.evaluate();
  return success();
}

std::shared_ptr<PaintLiquifySession> PaintLayerCommands::liquify_session(const Uuid& layer, const PaintTileMap& pixels) {
  const auto found = std::ranges::find(liquify_sessions_, layer, &LiquifySession::layer);
  if (found != liquify_sessions_.end()) {
    if (found->last == pixels) return found->state;
    liquify_sessions_.erase(found);
  }
  auto state = std::make_shared<PaintLiquifySession>();
  state->origin = pixels;
  liquify_sessions_.push_back({layer, pixels, state});
  return state;
}

bool PaintLayerCommands::finish_liquify_sessions(bool committed) {
  bool usable = true;
  for (auto session = liquify_sessions_.begin(); session != liquify_sessions_.end();) {
    const bool failed = session->state->gpu_failed;
    usable = usable && !failed;
    const auto* layer = editor_.session_.document.raster.find_paint_layer(session->layer);
    if (!committed || failed || !layer) {
      session = liquify_sessions_.erase(session);
      continue;
    }
    session->last = layer->tiles;
    ++session;
  }
  return usable;
}

void PaintLayerCommands::forget_liquify_snapshots_of_other_documents() {
  const auto document = editor_.session.document_session_generation();
  if (document == liquify_snapshot_document_) return;
  liquify_snapshots_.clear();
  liquify_snapshot_document_ = document;
}

void PaintLayerCommands::set_liquify_snapshot(const Uuid& layer, PaintTileMap pixels) {
  forget_liquify_snapshots_of_other_documents();
  std::erase_if(liquify_snapshots_, [&](const LiquifySnapshot& snapshot) { return snapshot.layer == layer; });
  liquify_snapshots_.push_back({layer, std::make_shared<const PaintTileMap>(std::move(pixels))});
}

void PaintLayerCommands::clear_liquify_snapshot(const Uuid& layer) {
  forget_liquify_snapshots_of_other_documents();
  std::erase_if(liquify_snapshots_, [&](const LiquifySnapshot& snapshot) { return snapshot.layer == layer; });
  std::erase_if(liquify_sessions_, [&](const LiquifySession& session) { return session.layer == layer; });
}

bool PaintLayerCommands::has_liquify_snapshot(const Uuid& layer) {
  forget_liquify_snapshots_of_other_documents();
  return std::ranges::find(liquify_snapshots_, layer, &LiquifySnapshot::layer) != liquify_snapshots_.end();
}

PaintLayerCommands::LiquifyReconstruct PaintLayerCommands::liquify_reconstruct(const Uuid& layer, const PaintTileMap& pixels) {
  forget_liquify_snapshots_of_other_documents();
  const auto session = std::ranges::find(liquify_sessions_, layer, &LiquifySession::layer);
  const bool continues = session != liquify_sessions_.end() && session->last == pixels;
  const auto snapshot = std::ranges::find(liquify_snapshots_, layer, &LiquifySnapshot::layer);
  if (snapshot == liquify_snapshots_.end()) return {nullptr, continues};
  if (continues && session->state->origin == *snapshot->pixels) return {nullptr, true};
  return {snapshot->pixels, false};
}

ActionResult PaintLayerCommands::stream_paint_layer_tiles(const Uuid& id, PaintTileMap tiles) {
  if (!editor_.session_.transaction) return failure("Painting requires an active transaction");
  const auto* layer = editor_.session_.document.raster.find_paint_layer(id);
  if (!layer) return failure("Paint Layer is unavailable");
  if (editor_.session_.document.effective_lock(id, LockScope::full_branch)) return failure("Paint Layer is locked");
  auto replacement = *layer;
  if (layer->indexed) {
    // Eraser strokes and fills arrive as displayed pixels; map them back onto the
    // entries the transaction started from.
    const auto error = map_indexed_stream(editor_.session_.transaction->before.document, editor_.session.evaluated_document(), id,
                                          replacement, tiles);
    if (!error.empty()) return failure(error);
  } else {
    replacement.tiles = std::move(tiles);
  }
  replacement.floating.reset();
  if (!editor_.session_.document.raster.replace_paint_layer(id, std::move(replacement))) return failure("Paint Layer edit was rejected");
  editor_.evaluation_.set_quality(editor_.session_.transaction->kept_quality.value_or(EvaluationQuality::interactive));
  editor_.evaluate();
  return success();
}

bool PaintLayerCommands::refine_paint_layer_tiles(const Uuid& id, const PaintTileMap& expected, PaintTileMap tiles) {
  if (editor_.session_.transaction) return false;
  const auto* layer = editor_.session_.document.raster.find_paint_layer(id);
  if (!layer || layer->tiles != expected) return false;
  auto replacement = *layer;
  replacement.tiles = tiles;
  if (!editor_.session_.document.raster.replace_paint_layer(id, std::move(replacement))) return false;
  // History holds whole documents, so every step that kept the provisional pixels takes
  // the result too, or Redo would bring them back. The stroke's own step is the last one:
  // what came before it never held them.
  const auto refine = [&](HistorySnapshot& snapshot) {
    if (!snapshot.document) return false;
    const auto* held = snapshot.document->raster.find_paint_layer(id);
    if (!held || held->tiles != expected) return false;
    auto refined = *held;
    refined.tiles = tiles;
    auto document = std::make_shared<Document>(*snapshot.document);
    if (!document->raster.replace_paint_layer(id, std::move(refined))) return false;
    snapshot.document = std::move(document);
    return true;
  };
  for (auto entry = editor_.session_.undo.rbegin(); entry != editor_.session_.undo.rend(); ++entry) {
    (void)refine(entry->after);
    if (!refine(entry->before)) break;
  }
  // Undone later steps (an unrelated rename, say) were taken over the provisional pixels too.
  for (auto& entry : editor_.session_.redo) {
    (void)refine(entry.before);
    (void)refine(entry.after);
  }
  editor_.evaluate();
  return true;
}

ActionResult PaintLayerCommands::edit_paint_layers(const std::vector<Uuid>& layers, std::string_view label,
                                                   const std::function<std::string(PaintLayerIntent&)>& edit) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit)
    return failure("Editing Paint Layers requires an idle, open document");
  Document candidate = editor_.session_.document;
  bool changed = false;
  for (const auto& id : layers) {
    const auto* layer = editor_.session_.document.raster.find_paint_layer(id);
    if (!layer || editor_.session_.document.effective_lock(id, LockScope::full_branch)) return failure("Select unlocked Paint Layers");
    auto replacement = *layer;
    if (const auto error = edit(replacement); !error.empty()) return failure(error);
    if (replacement == *layer) continue;
    if (!candidate.raster.replace_paint_layer(id, std::move(replacement))) return failure("Paint Layer edit was rejected");
    changed = true;
  }
  if (!changed) return success();
  const auto before = editor_.snapshot();
  publish_component_edit(editor_.session_.document, std::move(candidate), layers);
  editor_.evaluate();
  editor_.push_history(std::string(label), before);
  return success();
}

ActionResult PaintLayerCommands::clear_paint_layers(const std::vector<Uuid>& layers) {
  for (const auto& id : layers)
    if (editor_.session_.document.paint_alpha_protected(id))
      return failure("Protect Alpha is on: clearing would change the layer's transparency");
  return edit_paint_layers(layers, "Clear Paint Layer", [](PaintLayerIntent& layer) {
    layer.tiles.clear();
    if (layer.indexed) layer.indexed->tiles.clear();
    return std::string{};
  });
}

ActionResult PaintLayerCommands::set_paint_layer_format(const std::vector<Uuid>& layers, PaintPixelFormat format) {
  return edit_paint_layers(layers, "Paint Layer Format", [format](PaintLayerIntent& layer) {
    if (layer.format == format) return std::string{};
    layer.format = format;
    for (auto& [key, tile] : layer.tiles) {
      PaintTile converted(format);
      for (std::size_t i = 0; i < kPaintTilePixels; ++i) converted.set_pixel(i, tile->pixel(i));
      tile = std::make_shared<const PaintTile>(std::move(converted));
    }
    return std::string{};
  });
}

ActionResult PaintLayerCommands::set_paint_layer_resampling(const std::vector<Uuid>& layers, PaintResampling resampling) {
  if (resampling > PaintResampling::lanczos) return failure("Unsupported Paint Layer resampling");
  return edit_paint_layers(layers, "Paint Layer Resampling", [resampling](PaintLayerIntent& layer) {
    layer.resampling = resampling;
    return std::string{};
  });
}

std::vector<Uuid> PaintLayerCommands::protect_alpha_targets(const std::vector<Uuid>& ids) const {
  const auto& document = editor_.session_.document;
  std::vector<Uuid> targets;
  for (const auto& id : ids) {
    const auto* group = document.find_group(id);
    if (document.raster.find_paint_layer(id) || (group && group->drawing_sheet)) targets.push_back(id);
  }
  return targets;
}

bool PaintLayerCommands::selection_protects_alpha() const {
  const auto targets = protect_alpha_targets(editor_.session_.selection.ordered);
  return !targets.empty() && std::ranges::all_of(targets, [this](const Uuid& id) {
    return editor_.session_.document.paint_alpha_protected(id);
  });
}

ActionResult PaintLayerCommands::toggle_selection_protect_alpha() {
  const auto targets = protect_alpha_targets(editor_.session_.selection.ordered);
  if (targets.empty()) return failure("Select a Paint Layer or Drawing Layer to protect its alpha");
  return set_protect_alpha(targets, !selection_protects_alpha());
}

ActionResult PaintLayerCommands::set_protect_alpha(const std::vector<Uuid>& layers, bool enabled) {
  auto targets = protect_alpha_targets(layers);
  if (targets.empty() || targets.size() != layers.size())
    return failure("Protect Alpha applies to Paint Layers and Drawing Layers");
  // A cel inherits its Drawing Layer's protection, so turning it off clears that too.
  if (!enabled) {
    const auto& document = editor_.session_.document;
    for (const auto& id : layers)
      for (auto cursor = document.parent_of(id); cursor; cursor = document.parent_of(*cursor))
        if (document.locks_of(*cursor).value_or(LockScopes{}).protects_alpha() &&
            std::ranges::find(targets, *cursor) == targets.end())
          targets.push_back(*cursor);
  }
  LockScopes mask;
  mask.set(LockScope::alpha, true);
  LockScopes value;
  value.set(LockScope::alpha, enabled);
  return editor_.hierarchy.set_target_locks(targets, mask, value, enabled ? "Protect Alpha" : "Unprotect Alpha");
}

ActionResult PaintLayerCommands::set_paint_layer_density(const std::vector<Uuid>& layers, double density) {
  if (!std::isfinite(density) || density < kMinimumPaintDensity || density > kMaximumPaintDensity)
    return failure("Paint Layer resolution is out of range");
  return edit_paint_layers(layers, "Paint Layer Resolution", [density](PaintLayerIntent& layer) {
    if (layer.density == density) return std::string{};
    if (!layer.tiles.empty() || (layer.indexed && !layer.indexed->tiles.empty())) return std::string{"Clear the Paint Layer before changing its resolution"};
    layer.density = density;
    return std::string{};
  });
}


const PixelSelectionState& PaintLayerCommands::pixel_selection_state() const noexcept { return editor_.session_.pixel_selection; }

}  // namespace vecto::core
