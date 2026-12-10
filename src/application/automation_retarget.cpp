// Retarget Maps over the automation bridge (vecto/core/automation_retarget.hpp): the same
// TimelineCommands as the Retarget Map window, with explicit maps and character roots.
#include "vecto/core/automation_retarget.hpp"

#include "automation_command_scope.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/rig_name_words.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <algorithm>

namespace vecto::core {
namespace {
LifecycleRefusal refuse(std::string code, std::string message) {
  return {std::move(code), std::move(message)};
}

std::optional<Uuid> node(const Document& document, const std::string& text) {
  if (!is_uuid_v7(text) || !document.contains_node(Uuid{text})) return std::nullopt;
  return Uuid{text};
}

const RetargetMap* map_of(const Document& document, const std::string& text) {
  if (!is_uuid_v7(text)) return nullptr;
  return find_retarget_map(document, Uuid{text});
}

RetargetMapView view_of(const Document& document, const RetargetMap& map, const AnimationSource* source,
                        const RigSynonyms* synonyms) {
  RetargetMapView view;
  view.map = map;
  view.report = retarget_map_report(document, map, source);
  if (synonyms) view.suggestions = suggest_retarget_pairs(document, map, *synonyms);
  return view;
}
}  // namespace

RetargetMapDescribeResult AutomationCommands::describe_retarget_maps(const RetargetMapDescribeRequest& request) const {
  RetargetMapDescribeResult result;
  result.state = state();
  if (!editor_.session_.document_open) {
    result.refusal = refuse("document_closed", "No document is open");
    return result;
  }
  if (request.maps.size() > kRetargetMapsDescribed) {
    result.refusal = refuse("limit_exceeded", "Describe at most 64 Retarget Maps");
    return result;
  }
  const auto& document = editor_.session_.document;
  // The roots that filter the listing must exist.
  std::optional<Uuid> source, target;
  if (!request.source.empty()) {
    source = node(document, request.source);
    if (!source) result.refused.push_back({request.source, {}, "not_found"});
  }
  if (!request.target.empty()) {
    target = node(document, request.target);
    if (!target) result.refused.push_back({request.target, {}, "not_found"});
  }
  const AnimationSource* clip_source{};
  if (!request.clip_source.empty()) {
    if (is_uuid_v7(request.clip_source)) clip_source = document.find_animation_source(Uuid{request.clip_source});
    if (!clip_source) result.refused.push_back({request.clip_source, {}, "not_found"});
  }
  std::vector<const RetargetMap*> chosen;
  for (const auto& id : request.maps) {
    const auto* map = map_of(document, id);
    if (!map) {
      result.refused.push_back({id, {}, "not_found"});
      continue;
    }
    chosen.push_back(map);
  }
  if (!result.refused.empty()) {
    result.refusal = refuse("refused_targets", "One or more IDs do not exist");
    return result;
  }
  if (request.maps.empty())
    for (const auto& map : document.retarget_maps()) chosen.push_back(&map);
  std::erase_if(chosen, [&](const RetargetMap* map) {
    return (source && map->source != *source) || (target && map->target != *target);
  });
  if (chosen.size() > kRetargetMapsDescribed) {
    result.refusal = refuse("limit_exceeded", "More than 64 Retarget Maps match; name the source, target or maps");
    return result;
  }
  for (const auto* map : chosen) result.maps.push_back(view_of(document, *map, clip_source, request.synonyms));
  return result;
}

RetargetMapEditReceipt AutomationCommands::edit_retarget_maps(const AutomationState& expected,
                                                              const RetargetMapEditRequest& request) {
  RetargetMapEditReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  const auto& document = editor_.session_.document;
  auto& timeline = editor_.timeline;
  // Every kind but Create names a stored map.
  const RetargetMap* stored{};
  if (request.kind != RetargetMapEditKind::create) {
    stored = map_of(document, request.map);
    if (!stored) {
      receipt.refused.push_back({request.map, {}, "not_found"});
      return finish(refuse("refused_targets", "The Retarget Map does not exist; nothing changed"));
    }
  }
  std::optional<Uuid> source, target;
  if (request.kind == RetargetMapEditKind::create) {
    source = node(document, request.source);
    target = node(document, request.target);
    if (!source) receipt.refused.push_back({request.source, {}, "not_found"});
    if (!target) receipt.refused.push_back({request.target, {}, "not_found"});
    if (!receipt.refused.empty())
      return finish(refuse("refused_targets", "A character root does not exist; nothing changed"));
  }
  std::optional<RetargetMap> replacement;
  if (request.kind == RetargetMapEditKind::set) {
    if (!request.value) return finish(refuse("invalid_request", "Set needs the whole map"));
    replacement = *request.value;
    replacement->id = stored->id;
    if (replacement->source.empty()) replacement->source = stored->source;
    if (replacement->target.empty()) replacement->target = stored->target;
  }
  if (request.kind == RetargetMapEditKind::mirror) {
    const auto& synonyms = request.synonyms ? *request.synonyms : starter_rig_synonyms();
    replacement = mirror_retarget_pairs(document, *stored, synonyms);
    if (*replacement == *stored)
      return finish(refuse("no_change", "No pair has a mirrored partner on both characters; nothing changed"));
  }
  const Uuid edited = stored ? stored->id : Uuid{};
  AutomationCommandScope scope(editor_);
  ActionResult result{true, {}};
  Uuid created;
  switch (request.kind) {
    case RetargetMapEditKind::create:
      result = timeline.create_retarget_map(*source, *target, &created);
      break;
    case RetargetMapEditKind::set:
    case RetargetMapEditKind::mirror:
      result = timeline.set_retarget_map(*replacement);
      break;
    case RetargetMapEditKind::remove:
      result = timeline.remove_retarget_map(edited);
      break;
    case RetargetMapEditKind::reverse:
      result = timeline.make_reverse_retarget_map(edited, &created);
      break;
  }
  const auto outcome = scope.finish(result.ok);
  if (!result.ok) return finish(refuse("operation_failed", result.message));
  receipt.committed = true;
  receipt.history_recorded = outcome.recorded;
  receipt.label = outcome.label;
  receipt.map = created.empty() ? edited.text() : created.text();
  return finish();
}

}  // namespace vecto::core
