#include "lens_flare_preset_editing.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/effect_commands.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>

// Lens Flare presets (LF-3): Apply (Keep / Replace) and Add Its Elements (Merge) on
// the selected Lens Flare FX, one undo step through the ordinary FX edit path.
namespace vecto::core {
namespace {
const EffectEntry* find_entry(const Document& document, const EffectSelection& target) {
  const auto* entries = document.effects.effect_entries(target.definition, target.effect);
  if (!entries) return nullptr;
  const auto found = std::ranges::find(*entries, target.effect, &EffectEntry::id);
  return found == entries->end() ? nullptr : &*found;
}

// The light values a Replace resets (everything but Strength that a preset never owns).
LensFlarePatch light_values(const LensFlareSettings& settings) {
  LensFlarePatch light;
  for (const auto& p : lens_flare_properties())
    if (p.id != "lens_flare.strength" && !lens_flare_preset_owns(p.id)) light.*p.patch = settings.*p.member;
  light.source_mode = settings.source_mode;
  light.light_color = settings.light_color;
  light.use_member_color = settings.use_member_color;
  light.use_member_opacity = settings.use_member_opacity;
  light.use_member_size = settings.use_member_size;
  light.normalize = settings.normalize;
  return light;
}

void merge_patch(LensFlarePatch& into, const LensFlarePatch& from) {
  for (const auto& p : lens_flare_properties())
    if (from.*p.patch) into.*p.patch = from.*p.patch;
  if (from.source_mode) into.source_mode = from.source_mode;
  if (from.light_color) into.light_color = from.light_color;
  if (from.flicker_style) into.flicker_style = from.flicker_style;
  if (from.dirt_source) into.dirt_source = from.dirt_source;
  if (from.dirt_surface) into.dirt_surface = from.dirt_surface;
  if (from.surface_seed) into.surface_seed = from.surface_seed;
  if (from.surface_scale) into.surface_scale = from.surface_scale;
  if (from.use_member_color) into.use_member_color = from.use_member_color;
  if (from.use_member_opacity) into.use_member_opacity = from.use_member_opacity;
  if (from.use_member_size) into.use_member_size = from.use_member_size;
  if (from.normalize) into.normalize = from.normalize;
}
} // namespace

std::vector<LensFlarePresetEdit> lens_flare_preset_edits(const Document& document,
    const std::vector<EffectSelection>& effects, const LensFlarePresetValues& values, LensFlarePresetMode mode,
    std::string& error) {
  std::vector<LensFlarePresetEdit> edits;
  for (const auto& target : effects) {
    if (std::ranges::any_of(edits, [&](const LensFlarePresetEdit& edit) { return edit.target == target; })) continue;
    const auto* entry = find_entry(document, target);
    if (!entry || entry->type != EffectType::lens_flare) {
      error = "Select Lens Flare FX to apply a preset";
      return {};
    }
    // Fresh IDs per FX: element IDs never repeat across FX and never pick up tracks.
    const auto fresh = renew_lens_flare_preset(values);
    const auto next = apply_lens_flare_preset(entry->lens_flare, fresh, mode);
    if (!next) {
      error = "The preset's elements do not fit: a Lens Flare holds at most 32 elements and 16 groups";
      return {};
    }
    LensFlarePresetEdit edit{target, {}, {}};
    auto& properties = edit.properties;
    properties.lens_flare_elements = LensFlareElementsEdit{target.effect, next->elements, next->groups};
    if (mode != LensFlarePresetMode::merge) properties.lens_flare = lens_flare_preset_look_for(entry->lens_flare, fresh);
    if (mode == LensFlarePresetMode::replace) {
      merge_patch(*properties.lens_flare, light_values(*next));
      properties.lens_flare_light.emplace(std::nullopt);
      if (!entry->lens_flare_occluders.empty()) {
        auto& occluders = properties.lens_flare_occluders.emplace();
        for (const auto& slot : entry->lens_flare_occluders) occluders.remove_slots.push_back(slot.id);
      }
      if (!entry->fields.empty()) properties.fields.emplace();
      const auto prefix = effect_animation_property(target.effect, "lens_flare.");
      for (const auto& track : document.container_animation_tracks())
        if (track.owner == target.definition && track.property.starts_with(prefix)) edit.tracks.push_back(track.id);
    }
    edits.push_back(std::move(edit));
  }
  if (edits.empty()) error = "Select Lens Flare FX to apply a preset";
  return edits;
}

ActionResult EffectCommands::apply_lens_flare_preset(const std::vector<EffectSelection>& effects,
    const LensFlarePresetValues& values, LensFlarePresetMode mode, std::string label) {
  if (!editor_.session_.document_open) return {false, "Open a document to apply a Lens Flare preset"};
  if (editor_.session_.transaction) return {false, "Finish the active edit before applying a preset"};
  std::string error;
  const auto edits = lens_flare_preset_edits(editor_.session_.document, effects, values, mode, error);
  if (edits.empty()) return {false, error};
  std::vector<Uuid> owners;
  for (const auto& edit : edits) owners.push_back(edit.target.definition);
  if (auto begun = editor_.session.begin_target_transaction(label, owners); !begun.ok) return begun;
  // Replace: the Lens Flare tracks go first, so the preset's values land as base values.
  for (const auto& edit : edits)
    for (const auto& track : edit.tracks)
      if (!editor_.session_.document.delete_animation_track(track)) {
        (void)editor_.session.cancel_transaction();
        return {false, "The Lens Flare animation could not be removed; nothing changed"};
      }
  auto& selection = editor_.timeline_.timeline_selection;
  const auto deleted = [&](const Uuid& track) {
    return std::ranges::any_of(edits, [&](const LensFlarePresetEdit& edit) {
      return std::ranges::find(edit.tracks, track) != edit.tracks.end();
    });
  };
  std::erase_if(selection.tracks, deleted);
  std::erase_if(selection.keys, [&](const auto& key) { return deleted(key.track); });
  if (selection.primary_key && deleted(selection.primary_key->track)) selection.primary_key.reset();
  for (const auto& edit : edits) {
    const auto result = set_effect_properties({edit.target}, edit.properties, label);
    if (!result.ok) {
      (void)editor_.session.cancel_transaction();
      return result;
    }
  }
  return editor_.session.commit_transaction();
}
} // namespace vecto::core
