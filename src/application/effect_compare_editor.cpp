#include "vecto/core/editor_core.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/graph_effects.hpp"
#include "vecto/core/motion_commands.hpp"
#include "lens_flare_preset_editing.hpp"
#include <algorithm>

namespace vecto::core {
struct EffectCompareState final {
  std::uint64_t token{}, session{}, revision{};
  Uuid document, artboard;
  std::vector<Uuid> owners;
  std::optional<EffectSelection> inspected;
  std::optional<Document> candidate;
};

bool EffectCommands::effect_compare_context_valid() const noexcept {
  return editor_.tools_.effect_compare && editor_.session_.document_open && !editor_.session_.transaction &&
      editor_.tools_.effect_compare->document == editor_.session_.document.id() &&
      editor_.tools_.effect_compare->session == editor_.session_.document_session_generation &&
      editor_.tools_.effect_compare->revision == editor_.session_.document.mutation_revision() &&
      editor_.tools_.effect_compare->artboard == editor_.session_.active_artboard_id &&
      editor_.tools_.effect_compare->owners == editor_.session_.selection.ordered &&
      editor_.tools_.effect_compare->inspected == editor_.session_.selected_effect;
}

std::uint64_t EffectCommands::effect_compare_token() const noexcept {
  return effect_compare_context_valid() ? editor_.tools_.effect_compare->token : 0;
}

const Document& EffectCommands::effect_preview_document() const noexcept {
  return effect_compare_context_valid() && editor_.tools_.effect_compare->candidate
      ? *editor_.tools_.effect_compare->candidate : editor_.motion.animation_display_document();
}

ActionResult EffectCommands::begin_effect_preview(const Uuid& target, EffectType type, std::size_t index,
                                                   const std::vector<EffectSelection>& selection, bool append_to_group) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.motion.motion_audition_active())
    return {false, "Finish the active edit before previewing an effect"};
  // Evaluate the source between candidates, including when two candidates have
  // the same source revision. Reuse the ordinary incremental invalidation path.
  if (editor_.tools_.effect_compare) end_effect_compare(editor_.tools_.effect_compare->token);
  auto state = std::make_shared<EffectCompareState>();
  state->candidate = editor_.session_.document;
  if (state->candidate->effects.add_effect(target, type, index, selection, append_to_group).text().empty())
    return {false, "Select an editable Style or drawable owner"};
  state->token = ++editor_.tools_.effect_compare_sequence;
  state->session = editor_.session_.document_session_generation;
  state->revision = editor_.session_.document.mutation_revision();
  state->document = editor_.session_.document.id(); state->artboard = editor_.session_.active_artboard_id;
  state->owners = editor_.session_.selection.ordered; state->inspected = editor_.session_.selected_effect;
  editor_.tools_.effect_compare = std::move(state);
  editor_.evaluate();
  return {true, {}};
}

// A preset hovered in the Lens Flare gallery (LF-3): the selected FX as the preset
// would leave them, shown through the same compare candidate as a hovered FX.
ActionResult EffectCommands::begin_lens_flare_preset_preview(const std::vector<EffectSelection>& effects,
                                                             const LensFlarePresetValues& values,
                                                             LensFlarePresetMode mode) {
  if (!editor_.session_.document_open || editor_.session_.transaction || editor_.motion.motion_audition_active())
    return {false, "Finish the active edit before previewing a preset"};
  std::string error;
  const auto edits = lens_flare_preset_edits(editor_.session_.document, effects, values, mode, error);
  if (edits.empty()) return {false, error};
  if (editor_.tools_.effect_compare) end_effect_compare(editor_.tools_.effect_compare->token);
  auto state = std::make_shared<EffectCompareState>();
  state->candidate = editor_.session_.document;
  for (const auto& edit : edits) {
    for (const auto& track : edit.tracks) (void)state->candidate->delete_animation_track(track);
    if (!state->candidate->effects.set_effect_properties({edit.target}, edit.properties))
      return {false, "The preset cannot be previewed on this Lens Flare"};
  }
  state->token = ++editor_.tools_.effect_compare_sequence;
  state->session = editor_.session_.document_session_generation;
  state->revision = editor_.session_.document.mutation_revision();
  state->document = editor_.session_.document.id(); state->artboard = editor_.session_.active_artboard_id;
  state->owners = editor_.session_.selection.ordered; state->inspected = editor_.session_.selected_effect;
  editor_.tools_.effect_compare = std::move(state);
  editor_.evaluate();
  return {true, {}};
}

ActionResult EffectCommands::begin_effect_compare(const std::vector<EffectSelection>& effects, bool mask_preview) {
  if (!editor_.session_.document_open || editor_.session_.transaction) return {false, "Finish the active edit before comparing effects"};
  if (effects.empty() || effects.size() > 256) return {false, "Select 1–256 masks or Curves effects to compare"};
  std::vector<EffectSelection> targets;
  for (const auto& target : effects) {
    // A Style definition's effect or an FX node of an object's graph (graph_effects.hpp).
    const auto& document = editor_.session_.document;
    const auto* entries = document.effects.effect_entries(target.definition, target.effect);
    if (!entries || (!document.appearance.find_style_definition(target.definition) &&
                     !graph_effect_tag(document, target.definition, target.effect)))
      return {false, "The compared effect definition is unavailable"};
    const auto found = std::ranges::find(*entries, target.effect, &EffectEntry::id);
    if (found == entries->end() || (found->type != EffectType::curves && found->type != EffectType::hsv_curves && found->type != EffectType::mask) ||
        (mask_preview && found->type != EffectType::mask && found->type != EffectType::hsv_curves)) return {false, "Select a mask or Curves effect"};
    if (std::ranges::find(targets, target) == targets.end()) targets.push_back(target);
  }
  auto state = std::make_shared<EffectCompareState>();
  state->token = ++editor_.tools_.effect_compare_sequence;
  state->session = editor_.session_.document_session_generation;
  state->revision = editor_.session_.document.mutation_revision();
  state->document = editor_.session_.document.id(); state->artboard = editor_.session_.active_artboard_id;
  state->owners = editor_.session_.selection.ordered; state->inspected = editor_.session_.selected_effect;
  editor_.tools_.effect_compare = std::move(state);
  editor_.evaluation_.evaluator().set_effect_compare_targets(std::move(targets), mask_preview);
  editor_.evaluate();
  return {true, {}};
}

ActionResult EffectCommands::begin_document_preview(Document candidate) {
  if (!editor_.session_.document_open || editor_.session_.transaction)
    return {false, "Finish the active edit before previewing"};
  if (candidate.id() != editor_.session_.document.id()) return {false, "The preview is of another document"};
  if (editor_.tools_.effect_compare) end_effect_compare(editor_.tools_.effect_compare->token);
  auto state = std::make_shared<EffectCompareState>();
  state->candidate = std::move(candidate);
  state->token = ++editor_.tools_.effect_compare_sequence;
  state->session = editor_.session_.document_session_generation;
  state->revision = editor_.session_.document.mutation_revision();
  state->document = editor_.session_.document.id();
  state->artboard = editor_.session_.active_artboard_id;
  state->owners = editor_.session_.selection.ordered;
  state->inspected = editor_.session_.selected_effect;
  editor_.tools_.effect_compare = std::move(state);
  editor_.evaluate();
  return {true, {}};
}

void EffectCommands::clear_effect_compare_preview() {
  // A preview candidate's change log named its owners; the restored document's
  // does not. Re-evaluate them so no previewed effect survives in reused items.
  if (editor_.tools_.effect_compare && editor_.tools_.effect_compare->candidate) {
    auto& evaluator = editor_.evaluation_.evaluator();
    evaluator.invalidate_owners(editor_.tools_.effect_compare->owners);
    evaluator.invalidate_owners(editor_.tools_.effect_compare->candidate->last_changed_nodes());
  }
  editor_.tools_.effect_compare.reset();
  editor_.evaluation_.evaluator().set_effect_compare_targets({});
}

void EffectCommands::end_effect_compare(std::uint64_t token) {
  if (!editor_.tools_.effect_compare || !token || editor_.tools_.effect_compare->token != token) return;
  clear_effect_compare_preview();
  editor_.evaluate();
}
}  // namespace vecto::core
