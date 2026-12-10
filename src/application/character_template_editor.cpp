// Character template commands (DrawingLayerCommands; vecto/core/character_template.hpp).
#include "vecto/core/drawing_layer_commands.hpp"

#include "vecto/core/character_template.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"

namespace vecto::core {
namespace {
ActionResult failure(std::string message) { return {false, std::move(message)}; }

std::string trimmed(std::string text) {
  const auto first = text.find_first_not_of(" \t");
  if (first == std::string::npos) return {};
  const auto last = text.find_last_not_of(" \t");
  return text.substr(first, last - first + 1);
}
}  // namespace

ActionResult DrawingLayerCommands::save_character_template(const Uuid& owner, const std::string& name,
                                                           const RigSynonyms& synonyms, Uuid* added) {
  if (editor_.session_.transaction) return failure("Finish the active edit before saving a template");
  const auto& doc = editor_.session_.document;
  const auto* definition = doc.characters.find(owner);
  if (!definition) return failure("This object has no Character Definition");
  if (definition->chains.empty()) return failure("Add chains to the character before saving it as a template");
  const auto label = trimmed(name);
  if (label.empty()) return failure("Name the template");
  if (doc.character_templates.find_named(label)) return failure("Another template is named \"" + label + "\"");
  auto pattern = character_template_from(doc, *definition, label, synonyms);
  if (auto problem = character_template_problem(pattern); !problem.empty()) return failure(std::move(problem));
  const auto id = pattern.id;
  auto candidate = doc;
  if (!candidate.character_templates.set(std::move(pattern))) return failure("The template could not be saved");
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Save Character Template", before);
  if (added) *added = id;
  return {true, {}};
}

ActionResult DrawingLayerCommands::rename_character_template(const Uuid& id, const std::string& name) {
  if (editor_.session_.transaction) return failure("Finish the active edit before renaming a template");
  const auto& doc = editor_.session_.document;
  const auto* current = doc.character_templates.find(id);
  if (!current) return failure("The template no longer exists");
  const auto label = trimmed(name);
  if (label.empty()) return failure("Name the template");
  if (label == current->name) return {true, {}};
  if (const auto* named = doc.character_templates.find_named(label); named && named->id != id)
    return failure("Another template is named \"" + label + "\"");
  auto pattern = *current;
  pattern.name = label;
  if (auto problem = character_template_problem(pattern); !problem.empty()) return failure(std::move(problem));
  auto candidate = doc;
  if (!candidate.character_templates.set(std::move(pattern))) return failure("The template could not be renamed");
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Rename Character Template", before);
  return {true, {}};
}

ActionResult DrawingLayerCommands::remove_character_template(const Uuid& id) {
  if (editor_.session_.transaction) return failure("Finish the active edit before deleting a template");
  const auto& doc = editor_.session_.document;
  if (!doc.character_templates.find(id)) return failure("The template no longer exists");
  auto candidate = doc;
  (void)candidate.character_templates.remove(id);
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Delete Character Template", before);
  return {true, {}};
}

ActionResult DrawingLayerCommands::add_character_template(CharacterTemplate pattern, Uuid* added) {
  if (editor_.session_.transaction) return failure("Finish the active edit before adding a template");
  const auto& doc = editor_.session_.document;
  // Adding the same template again (same name and chains) reuses it: nothing changes, no undo step.
  pattern.name = trimmed(pattern.name);
  for (const auto& existing : doc.character_templates.all()) {
    if (existing.name != pattern.name || existing.chains != pattern.chains || existing.size != pattern.size ||
        existing.size_chain != pattern.size_chain)
      continue;
    if (added) *added = existing.id;
    return {true, "The document already has this template"};
  }
  if (doc.character_templates.all().size() >= kMaximumCharacterTemplates)
    return failure("A document holds at most 256 character templates");
  pattern.id = make_uuid_v7();
  pattern.name = doc.character_templates.unique_name(trimmed(pattern.name));
  if (auto problem = character_template_problem(pattern); !problem.empty()) return failure(std::move(problem));
  const auto id = pattern.id;
  auto candidate = doc;
  if (!candidate.character_templates.set(std::move(pattern))) return failure("The template could not be added");
  const auto before = editor_.snapshot();
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  editor_.push_history("Add Character Template", before);
  if (added) *added = id;
  return {true, {}};
}

}  // namespace vecto::core
