#include "vecto/core/editor_core.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }
ActionResult success() { return {true, {}}; }
}  // namespace

void EditorCore::sync_animation_layer_view() {
  auto& document = session_.document;
  if (timeline_.record_layer && !document.find_animation_layer(*timeline_.record_layer)) timeline_.record_layer.reset();
  if (timeline_.solo_layer && !document.find_animation_layer(*timeline_.solo_layer)) timeline_.solo_layer.reset();
  auto& selection = timeline_.timeline_selection;
  std::erase_if(selection.layers, [&](const Uuid& layer) { return !document.find_animation_layer(layer); });
  if (selection.layer && !document.find_animation_layer(*selection.layer))
    selection.layer = selection.layers.empty() ? std::nullopt : std::optional{selection.layers.back()};
  if (timeline_.source_clip && !document.find_animation_clip(*timeline_.source_clip)) timeline_.source_clip.reset();
  std::erase_if(selection.clips, [&](const Uuid& clip) { return !document.find_animation_clip(clip); });
  document.set_animation_layer_view({timeline_.record_layer, timeline_.solo_layer, timeline_.source_clip});
}

ActionResult TimelineCommands::add_animation_layer(const Uuid& root, std::string name, Uuid* created) {
  if (editor_.session_.transaction) return failure("Finish the active edit before adding a layer");
  const auto before = editor_.snapshot();
  const auto layer = editor_.session_.document.add_animation_layer(root, std::move(name));
  if (!layer) return failure("A layer needs an object as its root");
  if (created) *created = *layer;
  // A new layer is selected, so the next edit goes straight into it.
  editor_.timeline_.timeline_selection.layer = *layer;
  editor_.timeline_.timeline_selection.layers = {*layer};
  editor_.timeline_.record_layer = *layer;
  editor_.evaluate();
  editor_.push_history("Add Animation Layer", before);
  return success();
}

ActionResult TimelineCommands::delete_animation_layer(const std::vector<Uuid>& layers) {
  if (editor_.session_.transaction) return failure("Finish the active edit before deleting a layer");
  if (layers.empty()) return failure("Select a layer first");
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  for (const auto& layer : layers)
    if (!candidate.delete_animation_layer(layer)) return failure("That layer no longer exists");
  editor_.session_.document = std::move(candidate);
  // Their keys and the selection of them leave with them.
  editor_.timeline_.timeline_selection.keys.clear();
  editor_.timeline_.timeline_selection.tracks.clear();
  editor_.timeline_.timeline_selection.primary_key.reset();
  editor_.sync_animation_layer_view();
  editor_.evaluate();
  editor_.push_history(layers.size() == 1 ? "Delete Animation Layer" : "Delete Animation Layers", before);
  return success();
}

ActionResult TimelineCommands::rename_animation_layer(const Uuid& layer, std::string name) {
  if (editor_.session_.transaction) return failure("Finish the active edit before renaming a layer");
  const auto before = editor_.snapshot();
  if (!editor_.session_.document.rename_animation_layer(layer, std::move(name)))
    return failure("A layer needs a name");
  editor_.evaluate();
  editor_.push_history("Rename Animation Layer", before);
  return success();
}

namespace {
// Keys a layer setting at the playhead when it is keyed, or when Auto Key is on; otherwise
// sets the authored value. Edits a candidate, so the caller can refuse the whole batch.
template<class Static>
bool set_layer_setting(Document& document, const TimelineSession& timeline, const Uuid& layer,
                       std::string_view property, AnimationValue value, AnimationInterpolation interpolation,
                       Static&& set_static) {
  const auto* track = document.find_base_animation_track(layer, property);
  const bool keyed = track ? track->enabled : timeline.auto_key;
  if (!keyed) return set_static(document);
  return document.upsert_base_animation_key(layer, std::string(property), timeline.current_frame, std::move(value),
                                            interpolation).has_value();
}
}  // namespace

ActionResult TimelineCommands::set_animation_layer_weight(const std::vector<Uuid>& layers, double weight) {
  if (layers.empty()) return failure("Select a layer first");
  if (!std::isfinite(weight) || weight < 0.0 || weight > 1.0) return failure("Layer weight must be between 0 and 1");
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  for (const auto& layer : layers) {
    if (!candidate.find_animation_layer(layer)) return failure("That layer no longer exists");
    if (!set_layer_setting(candidate, editor_.timeline_, layer, kAnimationLayerWeight, weight,
                           editor_.timeline_.default_interpolation,
                           [&](Document& document) { return document.set_animation_layer_weight(layer, weight); }))
      return failure("The layer weight could not be set");
  }
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  if (!editor_.session_.transaction) editor_.push_history("Set Layer Weight", before);
  return success();
}

ActionResult TimelineCommands::set_animation_layer_enabled(const std::vector<Uuid>& layers, bool enabled) {
  if (layers.empty()) return failure("Select a layer first");
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  for (const auto& layer : layers) {
    if (!candidate.find_animation_layer(layer)) return failure("That layer no longer exists");
    if (!set_layer_setting(candidate, editor_.timeline_, layer, kAnimationLayerEnabled, enabled,
                           AnimationInterpolation::step,
                           [&](Document& document) { return document.set_animation_layer_enabled(layer, enabled); }))
      return failure("The layer could not be changed");
  }
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  if (!editor_.session_.transaction) editor_.push_history(enabled ? "Enable Layer" : "Mute Layer", before);
  return success();
}

ActionResult TimelineCommands::set_animation_layer_blend(const std::vector<Uuid>& layers, AnimationLayerBlend blend) {
  if (editor_.session_.transaction) return failure("Finish the active edit before changing a layer's Mode");
  if (layers.empty()) return failure("Select a layer first");
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  for (const auto& layer : layers) {
    const auto* found = candidate.find_animation_layer(layer);
    if (!found) return failure("That layer no longer exists");
    if (!set_layer_setting(candidate, editor_.timeline_, layer, kAnimationLayerBlend,
                           std::string(animation_layer_blend_name(blend)), AnimationInterpolation::step,
                           [&](Document& document) { return document.set_animation_layer_blend(layer, blend, true); }))
      return failure("The layer's Mode could not be changed");
  }
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Set Layer Mode", before);
  return success();
}

ActionResult TimelineCommands::zero_animation_layer_key(const std::vector<Uuid>& layers) {
  if (editor_.session_.transaction) return failure("Finish the active edit before setting a Zero key");
  if (layers.empty()) return failure("Select a layer first");
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  const auto frame = editor_.timeline_.current_frame;
  for (const auto& layer : layers) {
    const auto* found = candidate.find_animation_layer(layer);
    if (!found) return failure("That layer no longer exists");
    if (found->tracks.empty()) return failure("Layer \"" + found->name + "\" has no keys yet, so it already adds nothing");
    if (animation_layer_blend_at(candidate, *found, frame) != AnimationLayerBlend::additive)
      return failure("Layer \"" + found->name + "\" is Override here, which has no Zero key: fade it out with Weight");
    if (!candidate.zero_animation_layer_keys(layer, frame, editor_.timeline_.default_interpolation))
      return failure("A Zero key cannot go here: it would cut a procedural motion on this layer");
  }
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Zero Layer Key", before);
  return success();
}

ActionResult TimelineCommands::set_animation_layer_mask(const Uuid& layer, std::vector<AnimationLayerMaskEntry> mask) {
  if (editor_.session_.transaction) return failure("Finish the active edit before changing a Mask");
  if (!editor_.session_.document.find_animation_layer(layer)) return failure("That layer no longer exists");
  const auto before = editor_.snapshot();
  if (!editor_.session_.document.set_animation_layer_mask(layer, std::move(mask)))
    return failure("A Mask entry must be the layer's root or inside it, listed once, with at least one of Position, "
                   "Rotation or Scale");
  editor_.evaluate();
  if (editor_.session_.document != before.document) editor_.push_history("Set Layer Mask", before);
  return success();
}

ActionResult TimelineCommands::move_animation_layer(const Uuid& layer, int direction) {
  if (editor_.session_.transaction) return failure("Finish the active edit before moving a layer");
  if (!editor_.session_.document.find_animation_layer(layer)) return failure("That layer no longer exists");
  const auto before = editor_.snapshot();
  if (!editor_.session_.document.move_animation_layer(layer, direction))
    return failure(direction > 0 ? "This layer is already the top layer on its root"
                                 : "This layer is already the bottom layer on its root");
  editor_.evaluate();
  editor_.push_history(direction > 0 ? "Move Layer Up" : "Move Layer Down", before);
  return success();
}

ActionResult TimelineCommands::merge_animation_layer_down(const Uuid& layer) {
  if (editor_.session_.transaction) return failure("Finish the active edit before merging a layer");
  const auto* found = editor_.session_.document.find_animation_layer(layer);
  if (!found) return failure("That layer no longer exists");
  const auto* target = animation_layer_merge_target(editor_.session_.document, *found);
  const auto target_id = target ? std::optional{target->id} : std::nullopt;
  const auto before = editor_.snapshot();
  if (auto refusal = editor_.session_.document.merge_animation_layer_down(layer); !refusal.empty())
    return failure(std::move(refusal));
  auto& timeline = editor_.timeline_;
  // Keys went to new tracks, and the target takes over as key target and selection.
  timeline.timeline_selection.keys.clear();
  timeline.timeline_selection.tracks.clear();
  timeline.timeline_selection.primary_key.reset();
  if (timeline.record_layer == layer) timeline.record_layer = target_id;
  timeline.timeline_selection.layer = target_id;
  timeline.timeline_selection.layers.clear();
  if (target_id) timeline.timeline_selection.layers.push_back(*target_id);
  editor_.sync_animation_layer_view();
  editor_.evaluate();
  editor_.push_history("Merge Layer Down", before);
  return success();
}

ActionResult TimelineCommands::set_record_layer(std::optional<Uuid> layer) {
  if (editor_.session_.transaction) return failure("Finish the active edit before changing the record target");
  if (layer && !editor_.session_.document.find_animation_layer(*layer)) return failure("That layer no longer exists");
  auto& timeline = editor_.timeline_;
  if (timeline.record_layer == layer) return success();
  timeline.record_layer = std::move(layer);
  editor_.sync_animation_layer_view();
  return success();
}

ActionResult TimelineCommands::set_solo_layer(std::optional<Uuid> layer) {
  if (editor_.session_.transaction) return failure("Finish the active edit before changing Solo");
  if (layer && !editor_.session_.document.find_animation_layer(*layer)) return failure("That layer no longer exists");
  if (editor_.timeline_.solo_layer == layer) return success();
  editor_.timeline_.solo_layer = std::move(layer);
  editor_.sync_animation_layer_view();
  // Audition has no undo step, but every frame it touches must evaluate again.
  editor_.session_.document.republish_animation_layers();
  editor_.evaluate();
  return success();
}

ActionResult TimelineCommands::select_animation_layer(std::optional<Uuid> layer) {
  if (!layer) return select_animation_layers({});
  return select_animation_layers({*layer});
}

ActionResult TimelineCommands::select_animation_layers(std::vector<Uuid> layers) {
  for (const auto& layer : layers)
    if (!editor_.session_.document.find_animation_layer(layer)) return failure("That layer no longer exists");
  auto& selection = editor_.timeline_.timeline_selection;
  selection.layer = layers.empty() ? std::nullopt : std::optional{layers.back()};
  selection.layers = std::move(layers);
  return success();
}

std::vector<const AnimationLayer*> TimelineCommands::visible_animation_layers() const {
  std::vector<const AnimationLayer*> result;
  const auto& document = editor_.session_.document;
  const auto& selected = editor_.session_.selection.ordered;
  const auto active = editor_.session_.active_artboard_id;
  // Top of the stack first, as layer lists read: the last layer to compose is listed first.
  const auto order = animation_layer_composition_order(document);
  for (auto it = order.rbegin(); it != order.rend(); ++it) {
    const auto& layer = **it;
    const auto* board = document.owning_artboard(layer.root);
    if (!board || board->id != active) continue;
    // A layer also shows when something inside its root is selected.
    const bool in_scope = editor_.timeline_.timeline_filter == TimelineFilter::document ||
        std::ranges::any_of(selected, [&](const Uuid& id) {
          for (std::optional<Uuid> cursor = id; cursor; cursor = document.parent_of(*cursor))
            if (*cursor == layer.root) return true;
          return false;
        });
    if (in_scope) result.push_back(&layer);
  }
  return result;
}

std::optional<Uuid> TimelineCommands::record_layer() const noexcept { return editor_.timeline_.record_layer; }
std::optional<Uuid> TimelineCommands::solo_layer() const noexcept { return editor_.timeline_.solo_layer; }
std::optional<Uuid> TimelineCommands::selected_animation_layer() const noexcept {
  return editor_.timeline_.timeline_selection.layer;
}
std::vector<Uuid> TimelineCommands::selected_animation_layers() const {
  const auto& selection = editor_.timeline_.timeline_selection;
  if (!selection.layers.empty()) return selection.layers;
  if (selection.layer) return {*selection.layer};
  return {};
}

}  // namespace vecto::core
