#include "vecto/core/editor.hpp"
#include <algorithm>

namespace vecto::core {
ActionResult ReferenceCommands::organize_references(ReferenceOrganization value, std::string label) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit) return {false, "Finish the active edit before organizing references"};
  if (!valid_reference_organization(value)) return {false, "Invalid reference folder hierarchy or ordering"};
  if (value == editor_.session_.document.reference_organization()) return {true, {}};
  const auto before = editor_.snapshot();
  (void)editor_.session_.document.set_reference_organization(std::move(value));
  editor_.push_history(std::move(label), before); return {true, {}};
}
ActionResult ReferenceCommands::change_reference_paths(const std::vector<ReferencePathEdit>& edits, std::string label) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit) return {false, "Finish the active edit before changing references"};
  for (const auto& edit : edits) if (edit.relative_path && (document_path().empty() ||
      reference_file_path(stored_reference_path(edit.locator, true, document_path())).is_absolute()))
    return {false, "Save the document on the same volume before making this reference relative"};
  auto candidate = editor_.session_.document;
  const auto result = edit_reference_paths(candidate, edits);
  if (!result.ok || candidate == editor_.session_.document) return result;
  // A path-only WAV edit needs the same accepted analysis under its new key.
  for (const auto& edit : edits) if (edit.use.kind == ReferenceKind::audio && !editor_.session_.document.raster.find_image(edit.use.owner)) {
    const SoundObjectIntent* old = editor_.session_.document.find_effector(edit.use.owner);
    if (!old) old = editor_.session_.document.find_field(edit.use.owner);
    if (old) if (auto data = editor_.evaluation_.evaluator().sound_audio(old->sound_audio.source)) {
      auto source = old->sound_audio.source; source.locator = edit.locator;
      editor_.evaluation_.evaluator().publish_sound_audio(candidate, sound_audio_key(source), std::move(data));
    }
  }
  const auto before = editor_.snapshot(); editor_.session_.document = std::move(candidate);
  editor_.evaluate(); editor_.push_history(std::move(label), before); return {true, {}};
}
ActionResult ReferenceCommands::apply_reference_changes(ReferenceChanges changes, std::string label, bool restore) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.session_.text_edit) return {false, "Finish the active edit before relinking references"};
  // Reuse source-specific validation, proxy reconciliation and memory budgets.
  // Staged command histories never become separate user-visible undo records.
  Editor staged;
  staged.session_.document = editor_.session_.document; staged.session_.document_open = true; staged.timeline_.current_frame = editor_.timeline_.current_frame;
  staged.session_.undo = editor_.session_.undo; staged.session_.redo = editor_.session_.redo;
  if (!changes.images.empty()) {
    const auto result = staged.images.replace_images(std::move(changes.images));
    if (!result.ok) return result;
  }
  for (auto& [id, source] : changes.alembic) {
    const auto result = staged.cameras.replace_alembic(id, std::move(source));
    if (!result.ok) return result;
  }
  for (const auto& [id, prepared] : changes.audio) {
    const auto result = staged.fields.set_sound_audio_source({id}, prepared);
    if (!result.ok) return result;
  }
  for (auto& [use, font] : changes.fonts) {
    const auto* text = staged.session_.document.find_text(use.owner);
    if (!text || (!restore && staged.session_.document.effective_lock(use.owner, LockScope::full_branch)) || !font.resource)
      return {false, "Font reference is no longer editable or its bytes are unavailable"};
    auto next = *text;
    auto link = std::ranges::find_if(next.linked_fonts, [&](const auto& item) { return item.family == use.slot && item.style == use.font_style; });
    if (restore && (link == next.linked_fonts.end() || *link != font)) return {false, "Font source changed during loading"};
    if (link == next.linked_fonts.end()) next.linked_fonts.push_back(std::move(font)); else *link = std::move(font);
    if (!staged.session_.document.replace_text(use.owner, std::move(next))) return {false, "Invalid linked font"};
  }
  for (const auto& [id, prepared] : changes.audio) {
    (void)id; editor_.evaluation_.evaluator().publish_sound_audio(staged.session_.document, sound_audio_key(prepared.source), prepared.data);
  }
  const auto before = editor_.snapshot(); const bool changed = editor_.session_.document != staged.session_.document;
  editor_.session_.document = std::move(staged.session_.document); editor_.evaluate();
  if (changed && !restore) editor_.push_history(std::move(label), before);
  return {true, {}};
}
ActionResult ReferenceCommands::replace_reference_font(const std::vector<ReferenceUse>& uses, const std::string& family) {
  if (family.empty() || editor_.session_.transaction || editor_.session_.text_edit || !editor_.session_.document_open) return {false, "Finish the active edit and choose a font family"};
  auto candidate = editor_.session_.document;
  const auto result = replace_reference_fonts(candidate, uses, family);
  if (!result.ok) return result;
  if (candidate == editor_.session_.document) return {true, {}};
  const auto before = editor_.snapshot(); editor_.session_.document = std::move(candidate); editor_.evaluate();
  editor_.push_history("Replace Reference Font", before); return {true, {}};
}

std::filesystem::path ReferenceCommands::document_path() const { return editor_.session_.path.value_or(std::filesystem::path{}); }

} // namespace vecto::core
