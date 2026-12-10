// Timeline commands for Retarget Maps and clip Root Motion (vecto/core/retarget_map.hpp).
// Document semantics live in src/document/retarget_map_document.cpp.
#include "vecto/core/editor_core.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/retarget_map.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <cmath>
#include <string>
#include <utility>

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }
ActionResult success() { return {true, {}}; }
}  // namespace

ActionResult TimelineCommands::preview_animation_source(const Uuid& source, const Uuid& root, std::optional<Uuid> layer,
                                                        std::optional<double> start,
                                                        const std::vector<AnimationClipBinding>& chosen,
                                                        std::optional<RootMotion> root_motion,
                                                        std::optional<Uuid> retarget_map, std::uint64_t* token) {
  if (editor_.session_.transaction) return failure("Finish the active edit before previewing a clip");
  if (start && !std::isfinite(*start)) return failure("That start frame is not valid.");
  Document candidate = editor_.session_.document;
  if (auto refusal = candidate.apply_animation_source(source, root, layer, start.value_or(editor_.timeline_.current_frame),
                                                      chosen, root_motion, retarget_map);
      !refusal.empty())
    return failure(std::move(refusal));
  // The preview shares the effect preview's candidate document (effect_commands.hpp).
  EffectCommands effects(editor_);
  auto result = effects.begin_document_preview(std::move(candidate));
  if (result.ok && token) *token = effects.effect_compare_token();
  return result;
}

void TimelineCommands::end_animation_source_preview(std::uint64_t token) { EffectCommands(editor_).end_effect_compare(token); }

ActionResult TimelineCommands::set_animation_clip_root_motion(const std::vector<Uuid>& clips,
                                                              std::optional<RootMotion> motion) {
  if (editor_.session_.transaction) return failure("Finish the active edit before changing Root Motion");
  if (clips.empty()) return failure("Select a clip first");
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  for (const auto& id : clips)
    if (!candidate.set_animation_clip_root_motion(id, motion)) return failure("That clip no longer exists");
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Root Motion", before);
  return success();
}

ActionResult TimelineCommands::create_retarget_map(const Uuid& source, const Uuid& target, Uuid* created) {
  if (editor_.session_.transaction) return failure("Finish the active edit before making a Retarget Map");
  auto& document = editor_.session_.document;
  if (find_retarget_map(document, source, target))
    return failure("These characters already have a map in this direction");
  RetargetMap map;
  map.id = make_uuid_v7();
  map.source = source;
  map.target = target;
  const auto before = editor_.snapshot();
  if (auto refusal = document.set_retarget_map(map); !refusal.empty()) return failure(std::move(refusal));
  if (created) *created = map.id;
  editor_.evaluate();
  editor_.push_history("New Retarget Map", before);
  return success();
}

ActionResult TimelineCommands::set_retarget_map(const RetargetMap& map) {
  if (editor_.session_.transaction) return failure("Finish the active edit before editing the Retarget Map");
  auto& document = editor_.session_.document;
  if (!find_retarget_map(document, map.id)) return failure("That Retarget Map no longer exists");
  const auto before = editor_.snapshot();
  if (auto refusal = document.set_retarget_map(map); !refusal.empty()) return failure(std::move(refusal));
  editor_.evaluate();
  editor_.push_history("Edit Retarget Map", before);
  return success();
}

ActionResult TimelineCommands::remove_retarget_map(const Uuid& map) {
  if (editor_.session_.transaction) return failure("Finish the active edit before deleting the Retarget Map");
  const auto before = editor_.snapshot();
  if (auto refusal = editor_.session_.document.remove_retarget_map(map); !refusal.empty())
    return failure(std::move(refusal));
  editor_.evaluate();
  editor_.push_history("Delete Retarget Map", before);
  return success();
}

ActionResult TimelineCommands::make_reverse_retarget_map(const Uuid& id, Uuid* created) {
  if (editor_.session_.transaction) return failure("Finish the active edit before making a reverse map");
  auto& document = editor_.session_.document;
  const auto* map = find_retarget_map(document, id);
  if (!map) return failure("That Retarget Map no longer exists");
  if (find_retarget_map(document, map->target, map->source))
    return failure("The reverse map already exists");
  auto reverse = reverse_retarget_map(*map);
  const auto before = editor_.snapshot();
  if (auto refusal = document.set_retarget_map(reverse); !refusal.empty()) return failure(std::move(refusal));
  if (created) *created = reverse.id;
  editor_.evaluate();
  editor_.push_history("Make Reverse Map", before);
  return success();
}

}  // namespace vecto::core
