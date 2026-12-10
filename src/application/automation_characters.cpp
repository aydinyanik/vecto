// Character Definitions over the automation bridge (vecto/core/automation_characters.hpp): the same
// DrawingLayerCommands as Attributes › Character › Character and Define Character, with explicit roots.
#include "vecto/core/automation_characters.hpp"

#include "automation_command_scope.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/rig_name_words.hpp"
#include "vecto/core/editor_core.hpp"

namespace vecto::core {
namespace {
LifecycleRefusal refuse(std::string code, std::string message) { return {std::move(code), std::move(message)}; }

std::optional<Uuid> node(const Document& document, const std::string& text) {
  if (!is_uuid_v7(text) || !document.contains_node(Uuid{text})) return std::nullopt;
  return Uuid{text};
}

CharacterView view_of(const Document& document, CharacterDefinition definition) {
  CharacterView view;
  view.problem = character_definition_problem(document, definition);
  for (const auto& chain : definition.chains) view.chain_lengths.push_back(character_chain_length(document, chain));
  view.size = character_size(document, definition);
  view.definition = std::move(definition);
  return view;
}
}  // namespace

CharacterDescribeResult AutomationCommands::describe_characters(std::span<const std::string> targets) const {
  CharacterDescribeResult result;
  result.state = state();
  if (!editor_.session_.document_open) {
    result.refusal = refuse("document_closed", "No document is open");
    return result;
  }
  // No targets: the document's templates only.
  if (targets.size() > kCharacterTargets) {
    result.refusal = refuse("limit_exceeded", "Describe at most 64 character roots");
    return result;
  }
  const auto& document = editor_.session_.document;
  result.templates = document.character_templates.all();
  for (const auto& target : targets) {
    const auto id = node(document, target);
    if (!id) {
      result.refused.push_back({target, {}, "not_found"});
      continue;
    }
    if (const auto* definition = document.characters.find(*id)) result.characters.push_back(view_of(document, *definition));
    else result.undefined.push_back(target);
  }
  if (!result.refused.empty()) result.refusal = refuse("refused_targets", "One or more IDs do not exist");
  return result;
}

CharacterSuggestResult AutomationCommands::suggest_character_chains(const std::string& owner,
                                                                    const RigSynonyms& synonyms,
                                                                    const std::string& template_id) const {
  CharacterSuggestResult result;
  result.state = state();
  if (!editor_.session_.document_open) {
    result.refusal = refuse("document_closed", "No document is open");
    return result;
  }
  const auto& document = editor_.session_.document;
  const auto id = node(document, owner);
  if (!id) {
    result.refusal = refuse("not_found", "The character root does not exist");
    return result;
  }
  const CharacterTemplate* pattern{};
  if (!template_id.empty()) {
    pattern = is_uuid_v7(template_id) ? document.character_templates.find(Uuid{template_id}) : nullptr;
    if (!pattern) {
      result.refusal = refuse("not_found", "The character template does not exist");
      return result;
    }
  }
  auto suggestion = pattern ? character_template_suggestion(document, *id, *pattern, synonyms)
                            : suggest_character(document, *id, synonyms);
  auto view = view_of(document, std::move(suggestion.definition));
  view.sources = std::move(suggestion.sources);
  result.suggestion = std::move(view);
  return result;
}

CharacterEditReceipt AutomationCommands::edit_characters(const AutomationState& expected,
                                                         const CharacterEditRequest& request) {
  CharacterEditReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  // Template edits name no character.
  if (request.kind == CharacterEditKind::rename_template || request.kind == CharacterEditKind::remove_template ||
      request.kind == CharacterEditKind::add_template) {
    const auto& templates = editor_.session_.document.character_templates;
    const bool found = is_uuid_v7(request.template_id) && templates.find(Uuid{request.template_id});
    if (request.kind != CharacterEditKind::add_template && !found) {
      receipt.refused.push_back({request.template_id, {}, "not_found"});
      return finish(refuse("refused_targets", "The character template does not exist; nothing changed"));
    }
    if (request.kind == CharacterEditKind::add_template && !request.character_template)
      return finish(refuse("invalid_request", "Add needs the whole template"));
    AutomationCommandScope scope(editor_);
    auto& rig = editor_.drawing_layers;
    ActionResult result{true, {}};
    if (request.kind == CharacterEditKind::rename_template) {
      result = rig.rename_character_template(Uuid{request.template_id}, request.name);
    } else if (request.kind == CharacterEditKind::remove_template) {
      result = rig.remove_character_template(Uuid{request.template_id});
    } else {
      Uuid added;
      result = rig.add_character_template(*request.character_template, &added);
      if (result.ok) receipt.template_id = added.text();
    }
    const auto outcome = scope.finish(result.ok);
    if (!result.ok) return finish(refuse("operation_failed", result.message));
    receipt.committed = true;
    receipt.history_recorded = outcome.recorded;
    receipt.label = outcome.label;
    return finish();
  }
  const auto owner = node(editor_.session_.document, request.owner);
  if (!owner) {
    receipt.refused.push_back({request.owner, {}, "not_found"});
    return finish(refuse("refused_targets", "The character root does not exist; nothing changed"));
  }
  if (request.kind == CharacterEditKind::set && !request.definition)
    return finish(refuse("invalid_request", "Set needs the whole definition"));
  auto definition = request.definition;
  if (definition) definition->owner = *owner;
  if (definition && request.kind == CharacterEditKind::set && !request.retarget_pose_given)
    if (const auto* current = editor_.session_.document.characters.find(*owner))
      definition->retarget_pose = current->retarget_pose;
  // GAME-045: Set keeps the Game Export settings; kind "game_character" edits them.
  if (definition && request.kind == CharacterEditKind::set)
    if (const auto* current = editor_.session_.document.characters.find(*owner))
      definition->game_export = current->game_export;
  AutomationCommandScope scope(editor_);
  auto& rig = editor_.drawing_layers;
  ActionResult result{true, {}};
  switch (request.kind) {
    case CharacterEditKind::define: result = rig.define_character(*owner, std::move(definition)); break;
    case CharacterEditKind::set: result = rig.set_character_definition(std::move(*definition), "Edit Character"); break;
    case CharacterEditKind::remove: result = rig.remove_character_definition(*owner); break;
    case CharacterEditKind::capture_pose: result = rig.capture_retarget_pose(*owner); break;
    case CharacterEditKind::apply_pose: result = rig.apply_retarget_pose(*owner); break;
    case CharacterEditKind::clear_pose: result = rig.clear_retarget_pose(*owner); break;
    case CharacterEditKind::save_template: {
      Uuid saved;
      result = rig.save_character_template(*owner, request.name,
                                           request.synonyms ? *request.synonyms : starter_rig_synonyms(), &saved);
      if (result.ok) receipt.template_id = saved.text();
      break;
    }
    case CharacterEditKind::rename_template:
    case CharacterEditKind::remove_template:
    case CharacterEditKind::add_template: break;  // above, without a character
  }
  const auto outcome = scope.finish(result.ok);
  if (!result.ok) return finish(refuse("operation_failed", result.message));
  receipt.committed = true;
  receipt.history_recorded = outcome.recorded;
  receipt.label = outcome.label;
  return finish();
}

}  // namespace vecto::core
