#include "vecto/core/image_commands.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/field_layers.hpp"

#include <algorithm>

namespace vecto::core {
namespace {
bool effect_track(std::string_view property, const Uuid& effect) {
  return property.starts_with(audio_effect_address(effect, "")) || property.starts_with("effect." + effect.text() + ".");
}
using CopyIds = std::vector<std::pair<std::string, std::string>>;
CopyIds renew_effect(AudioEffect& effect) {
  CopyIds ids;
  const auto renew = [&](Uuid& id) { const auto old = id.text(); id = make_uuid_v7(); ids.emplace_back(old, id.text()); };
  renew(effect.id);
  for (auto& layer : effect.fields) {
    renew(layer.id);
    for (auto& point : layer.remap) renew(point.id);
  }
  for (auto& layer : effect.fields) if (layer.parent_id)
    for (const auto& [old, id] : ids) if (layer.parent_id->text() == old) { layer.parent_id = Uuid{id}; break; }
  return ids;
}
std::string copied_property(std::string property, const CopyIds& ids) {
  for (const auto& [old, id] : ids) {
    const auto at = property.find(old);
    if (at != std::string::npos) property.replace(at, old.size(), id);
  }
  return property;
}
bool editable_audio(const Document& document, const Uuid& id) {
  const auto* image = document.raster.find_image(id);
  return image && has_audio_stream(*image) && !document.effective_lock(id, LockScope::full_branch) &&
      !document.effective_lock(id, LockScope::hierarchy);
}
ActionResult select_audio_fx_rows(EditorCore& editor, std::vector<AudioFxSelection> selection, bool record_history) {
  std::vector<Uuid> owners;
  std::vector<AudioFxSelection> unique;
  for (auto ref : selection) {
    const auto* tag = audio_fx_tag(editor.session_.document, ref);
    if (!tag) return {false, "Audio FX selection is unavailable"};
    ref.chain = tag->id;
    if (std::ranges::find(owners, ref.owner) == owners.end()) owners.push_back(ref.owner);
    if (std::ranges::find(unique, ref) == unique.end()) unique.push_back(ref);
  }
  if (!owners.empty()) {
    const auto result = editor.session.set_selection(owners, owners.front(), record_history);
    if (!result.ok) return result;
  }
  editor.session_.selected_audio_fx = std::move(unique);
  return {true, {}};
}
ActionResult commit(EditorCore& editor, Document candidate, std::string label, bool streaming = false,
                    std::vector<AudioFxSelection> selection = {}) {
  if (candidate == editor.session_.document) return {true, {}};
  if (!candidate.finite()) return {false, "Invalid Audio FX edit"};
  const auto before = editor.snapshot();
  editor.session_.document = std::move(candidate);
  if (!selection.empty()) (void)select_audio_fx_rows(editor, std::move(selection), false);
  editor.evaluate();
  if (!streaming && !editor.session_.transaction) editor.push_history(std::move(label), before);
  return {true, {}};
}
// Selection identifies the target chain, including when an effect is selected.
std::vector<AudioFxSelection> targets(const EditorCore& editor, const std::vector<Uuid>& owners) {
  std::vector<AudioFxSelection> result;
  for (const auto& owner : owners) {
    bool selected{};
    for (const auto& ref : editor.session_.selected_audio_fx) if (ref.owner == owner) {
      if (const auto* tag = audio_fx_tag(editor.session_.document, ref)) {
        const AudioFxSelection target{owner, {}, tag->id};
        if (std::ranges::find(result, target) == result.end()) result.push_back(target);
        selected = true;
      }
    }
    if (!selected) result.push_back({owner, {}});
  }
  return result;
}
template<class Edit>
ActionResult edit_chains(EditorCore& editor, const std::vector<AudioFxSelection>& refs, std::string label, Edit edit,
                         std::vector<AudioFxSelection> selection = {}) {
  if (refs.empty()) return {false, "Select an FX Chain"};
  auto candidate = editor.session_.document;
  std::vector<Uuid> seen;
  for (const auto& ref : refs) {
    if (!editable_audio(candidate, ref.owner)) return {false, "Audio clip is unavailable or locked"};
    const auto* tag = audio_fx_tag(editor.session_.document, ref);
    if (!tag) return {false, "FX Chain is unavailable"};
    const auto id = tag->id;
    if (std::ranges::find(seen, id) != seen.end()) continue;
    seen.push_back(id);
    if (!edit(candidate, id)) return {false, "FX Chain operation is unavailable"};
  }
  return commit(editor, std::move(candidate), std::move(label), false, std::move(selection));
}
template<class Edit>
ActionResult edit_effects(EditorCore& editor, const std::vector<AudioFxSelection>& refs, std::string label, Edit edit,
                          const std::vector<AudioFxSelection>& selection = {}) {
  if (refs.empty()) return {false, "Select an audio effect"};
  auto candidate = editor.session_.document;
  std::vector<Uuid> seen, emptied;
  for (const auto& ref : refs) {
    if (!editable_audio(candidate, ref.owner)) return {false, "Audio clip is unavailable or locked"};
    if (std::ranges::find(seen, ref.effect) != seen.end()) continue;
    const auto* tag = audio_fx_tag(candidate, ref);
    const auto* definition = tag ? audio_fx_definition(candidate, tag->id) : nullptr;
    if (!definition) return {false, "FX Chain is unavailable"};
    seen.push_back(ref.effect);
    const auto id = definition->id;
    auto chain = *definition->audio_fx;
    const auto found = std::ranges::find(chain.effects, ref.effect, &AudioEffect::id);
    if (found == chain.effects.end() || !animation_component_editable(candidate, {id, audio_effect_address(ref.effect, "enabled")}) ||
        !edit(candidate, id, chain, std::size_t(found - chain.effects.begin()))) return {false, "Audio effect operation is unavailable"};
    if (chain.effects.empty()) emptied.push_back(id);
    if (!candidate.appearance.set_audio_chain(id, std::move(chain))) return {false, "Audio effect operation is unavailable"};
  }
  // Match Style deletion: remove the tags of definitions emptied by this edit,
  // after processing every selected effect (including linked chain instances).
  std::vector<Uuid> empty_tags;
  for (const auto& tag : candidate.appearance.style_tags())
    if (std::ranges::find(emptied, tag.definition) != emptied.end()) empty_tags.push_back(tag.id);
  for (const auto& tag : empty_tags)
    if (!candidate.appearance.delete_style_tag(tag)) return {false, "Empty FX Chain is locked"};
  return commit(editor, std::move(candidate), std::move(label), false, selection);
}
}
std::vector<Uuid> ImageCommands::audio_fx_owners() const {
  std::vector<Uuid> owners;
  for (const auto& owner : editor_.session_.selection.ordered)
    if (editable_audio(editor_.session_.document, owner)) owners.push_back(owner);
  return owners;
}
const std::vector<AudioFxSelection>& ImageCommands::selected_audio_fx() const noexcept { return editor_.session_.selected_audio_fx; }
ActionResult ImageCommands::select_audio_fx(std::vector<AudioFxSelection> selection) {
  return select_audio_fx_rows(editor_, std::move(selection), true);
}
ActionResult ImageCommands::add_audio_fx() {
  auto candidate = editor_.session_.document;
  std::vector<AudioFxSelection> selection;
  for (const auto& owner : audio_fx_owners()) {
    const auto tag = candidate.appearance.add_audio_chain(owner);
    if (tag.empty()) return {false, "Cannot add FX Chain"};
    selection.push_back({owner, {}, tag});
  }
  if (selection.empty()) return {false, "Select a clip with audio"};
  return commit(editor_, std::move(candidate), "Add FX Chain", false, std::move(selection));
}
ActionResult ImageCommands::remove_audio_fx(const std::vector<Uuid>& owners) {
  return remove_audio_chains(targets(editor_, owners));
}
ActionResult ImageCommands::remove_audio_chains(const std::vector<AudioFxSelection>& refs) {
  return edit_chains(editor_, refs, "Remove FX Chains", [](Document& d, const Uuid& tag) { return d.appearance.delete_style_tag(tag); });
}
ActionResult ImageCommands::make_audio_fx_unique(const std::vector<AudioFxSelection>& refs) {
  auto selection = refs;
  for (auto& ref : selection) ref.effect = {};
  return edit_chains(editor_, refs, "Make FX Chain Unique", [](Document& d, const Uuid& tag) {
    return std::ranges::count(d.appearance.style_tags(), d.appearance.find_style_tag(tag)->definition,
        &StyleTagIntent::definition) == 1 || d.appearance.make_style_unique(tag);
  }, std::move(selection));
}
ActionResult ImageCommands::rename_audio_fx(const AudioFxSelection& ref, std::string name) {
  return edit_chains(editor_, {ref}, "Rename FX Chain", [&](Document& d, const Uuid& tag) { return d.appearance.rename_audio_chain(tag, name); });
}
namespace {
template<class Edit>
ActionResult edit_probes(EditorCore& editor, const std::vector<AudioProbeSelection>& refs, std::string label, Edit edit) {
  if (refs.empty()) return {false, "Select a Curve Probe"};
  auto candidate = editor.session_.document;
  std::vector<AudioProbeSelection> seen;
  for (const auto& ref : refs) {
    if (std::ranges::find(seen, ref) != seen.end()) continue;
    seen.push_back(ref);
    if (!editable_audio(candidate, ref.owner)) return {false, "Audio clip is unavailable or locked"};
    const auto* source = audio_probe(candidate, ref);
    if (!source || !edit(candidate, ref, *source)) return {false, "Curve Probe operation is unavailable"};
  }
  return commit(editor, std::move(candidate), std::move(label));
}
std::string probe_name(std::span<const AudioCurveProbe> probes) {
  for (std::size_t i = 1; ; ++i) {
    auto name = "Probe " + std::to_string(i);
    if (std::ranges::none_of(probes, [&](const auto& p) { return p.name == name; })) return name;
  }
}
}
ActionResult ImageCommands::add_audio_probes(const std::vector<Uuid>& owners) {
  if (owners.empty()) return {false, "Select an audio clip"};
  auto candidate = editor_.session_.document;
  std::vector<Uuid> seen;
  for (const auto& owner : owners) {
    if (std::ranges::find(seen, owner) != seen.end()) continue;
    seen.push_back(owner);
    if (!editable_audio(candidate, owner)) return {false, "Audio clip is unavailable or locked"};
    auto probes = candidate.raster.find_image(owner)->audio_probes;
    AudioCurveProbe probe; probe.name = probe_name(probes); probes.push_back(std::move(probe));
    if (!candidate.raster.set_audio_probes(owner, std::move(probes))) return {false, "Curve Probe limit reached"};
  }
  return commit(editor_, std::move(candidate), "Add Curve Probes");
}
ActionResult ImageCommands::remove_audio_probes(const std::vector<AudioProbeSelection>& refs) {
  return edit_probes(editor_, refs, "Remove Curve Probes", [](Document& d, const auto& ref, const auto&) {
    auto probes = d.raster.find_image(ref.owner)->audio_probes;
    std::erase_if(probes, [&](const auto& p) { return p.id == ref.probe; });
    std::vector<Uuid> tracks;
    for (const auto& track : d.base_animation_tracks())
      if (track.owner == ref.owner && track.property.starts_with(audio_probe_address(ref.probe, ""))) tracks.push_back(track.id);
    for (const auto& track : tracks) if (!d.delete_animation_track(track)) return false;
    return d.raster.set_audio_probes(ref.owner, std::move(probes));
  });
}
ActionResult ImageCommands::rename_audio_probes(const std::vector<AudioProbeSelection>& refs, std::string name) {
  return edit_probes(editor_, refs, "Rename Curve Probes", [&](Document& d, const auto& ref, auto probe) {
    probe.name = name; return d.raster.set_audio_probe(ref.owner, std::move(probe));
  });
}
ActionResult ImageCommands::reorder_audio_probes(const std::vector<AudioProbeSelection>& refs, std::size_t position) {
  return edit_probes(editor_, refs, "Reorder Curve Probes", [&](Document& d, const auto& ref, auto probe) {
    auto probes = d.raster.find_image(ref.owner)->audio_probes;
    if (position >= probes.size()) return false;
    std::erase_if(probes, [&](const auto& p) { return p.id == ref.probe; });
    probes.insert(probes.begin() + static_cast<std::ptrdiff_t>(position), std::move(probe));
    return d.raster.set_audio_probes(ref.owner, std::move(probes));
  });
}
ActionResult ImageCommands::duplicate_audio_probes(const std::vector<AudioProbeSelection>& refs) {
  return edit_probes(editor_, refs, "Duplicate Curve Probes", [](Document& d, const auto& ref, auto probe) {
    auto probes = d.raster.find_image(ref.owner)->audio_probes;
    probe.id = make_uuid_v7(); probe.name = probe_name(probes);
    const auto id = probe.id;
    const auto at = std::ranges::find(probes, ref.probe, &AudioCurveProbe::id);
    probes.insert(std::next(at), std::move(probe));
    if (!d.raster.set_audio_probes(ref.owner, std::move(probes))) return false;
    std::vector<AnimationTrack> tracks;
    for (const auto& track : d.base_animation_tracks())
      if (track.owner == ref.owner && track.property.starts_with(audio_probe_address(ref.probe, ""))) tracks.push_back(track);
    for (const auto& track : tracks)
      if (!d.paste_animation_track(track, {ref.owner, copied_property(track.property, {{ref.probe.text(), id.text()}})})) return false;
    return true;
  });
}
ActionResult ImageCommands::set_audio_curve(const std::vector<AudioProbeSelection>& refs, std::optional<Uuid> curve) {
  return edit_probes(editor_, refs, "Set Audio Curve", [&](Document& d, const auto& ref, auto probe) {
    probe.curve = curve; return d.raster.set_audio_probe(ref.owner, std::move(probe));
  });
}
ActionResult ImageCommands::set_audio_beat_source(const std::vector<AudioProbeSelection>& refs, std::optional<Uuid> source) {
  return edit_probes(editor_, refs, "Set Audio Beat Source", [&](Document& d, const auto& ref, auto probe) {
    probe.beat_source = source; return d.raster.set_audio_probe(ref.owner, std::move(probe));
  });
}
ActionResult ImageCommands::set_audio_field_probe_position(const AudioFxSelection& ref, const Uuid& layer, std::int64_t position) {
  const auto* tag = audio_fx_tag(editor_.session_.document, ref);
  if (!tag || !editable_audio(editor_.session_.document, ref.owner)) return {false, "Audio clip is unavailable or locked"};
  return edit_audio_fx({{tag->definition, audio_field_address(ref.effect, layer, "probe_position")}}, position);
}
ActionResult ImageCommands::add_audio_field(const std::vector<AudioFxSelection>& refs, std::string parameter, const Uuid& field) {
  return edit_effects(editor_, refs, "Assign Audio Field", [&](Document& d, const Uuid&, AudioFxChain& chain, std::size_t index) {
    auto& effect = chain.effects[index];
    const auto specs = audio_fx_numbers(effect.kind);
    if (!d.find_field(field) || effect.fields.size() >= 256 ||
        std::ranges::none_of(specs, [&](const auto& spec) { return spec.member == parameter; })) return false;
    FieldAssignment layer;
    layer.field_id = field; layer.target_properties = {parameter};
    layer.point_sampling = FieldPointSampling::per_point;
    effect.fields.push_back(std::move(layer));
    return true;
  });
}
ActionResult ImageCommands::remove_audio_field(const AudioFxSelection& ref, const Uuid& layer) {
  return edit_effects(editor_, {ref}, "Remove Audio Field", [&](Document&, const Uuid&, AudioFxChain& chain, std::size_t index) {
    auto& fields = chain.effects[index].fields;
    return std::erase_if(fields, [&](const auto& value) { return value.id == layer; }) != 0;
  });
}
ActionResult ImageCommands::transfer_audio_chain(const AudioFxSelection& ref, const Uuid& owner, const Uuid& before, bool copy, bool linked) {
  auto candidate = editor_.session_.document;
  const auto* source = audio_fx_tag(candidate, ref);
  const auto* appearance = candidate.appearance.appearance_of(owner);
  if (!source || !appearance || !editable_audio(candidate, ref.owner) || !editable_audio(candidate, owner))
    return {false, "FX Chain is unavailable or locked"};
  const auto tag = source->id;
  const auto index = before.empty() ? appearance->style_tags.size() :
      std::size_t(std::ranges::find(appearance->style_tags, before) - appearance->style_tags.begin());
  auto selected = tag;
  if (copy) selected = linked ? candidate.appearance.link_style_tag(tag, owner, index) : candidate.appearance.copy_style_tag(tag, owner, index);
  else if (before != tag && !candidate.appearance.move_style_tag(tag, owner, index)) return {false, "Cannot move FX Chain"};
  if (selected.empty()) return {false, "Cannot copy FX Chain"};
  return commit(editor_, std::move(candidate), copy ? "Copy FX Chain" : "Move FX Chain", false, {{owner, {}, selected}});
}
ActionResult ImageCommands::add_audio_effect(AudioEffectKind kind) {
  if (kind > AudioEffectKind::gate)
    return {false, "Unsupported audio effect"};
  auto candidate = editor_.session_.document;
  const auto refs = targets(editor_, audio_fx_owners());
  if (refs.empty()) return {false, "Select a clip with audio"};
  std::vector<std::pair<Uuid, Uuid>> added;
  std::vector<AudioFxSelection> selection;
  for (const auto& ref : refs) {
    const auto* existing = audio_fx_tag(candidate, ref);
    const auto tag = existing ? existing->id : candidate.appearance.add_audio_chain(ref.owner);
    const auto* definition = audio_fx_definition(candidate, tag);
    if (!definition) return {false, "Cannot add FX Chain"};
    const auto id = definition->id;
    if (const auto found = std::ranges::find(added, id, &std::pair<Uuid, Uuid>::first); found != added.end()) {
      selection.push_back({ref.owner, found->second, tag});
      continue;
    }
    auto chain = *definition->audio_fx;
    const auto effect = make_uuid_v7();
    chain.effects.push_back({effect, kind});
    if (!candidate.appearance.set_audio_chain(id, std::move(chain))) return {false, "Audio effect limit reached"};
    added.emplace_back(id, effect);
    selection.push_back({ref.owner, effect, tag});
  }
  return commit(editor_, std::move(candidate), "Add Audio Effect", false, std::move(selection));
}
ActionResult ImageCommands::remove_audio_effects(const std::vector<AudioFxSelection>& refs) {
  return edit_effects(editor_, refs, "Remove Audio Effects", [](Document&, const Uuid&, AudioFxChain& chain, std::size_t index) {
    // Like Style effects, removed component tracks stay dormant for undo/paste.
    chain.effects.erase(chain.effects.begin() + static_cast<std::ptrdiff_t>(index)); return true;
  });
}
std::vector<AudioEffectCopy> ImageCommands::copy_audio_effects(const std::vector<AudioFxSelection>& refs) const {
  std::vector<AudioEffectCopy> result;
  const auto& document = editor_.session_.document;
  for (const auto& ref : refs) {
    const auto* tag = audio_fx_tag(document, ref);
    const auto* definition = tag ? audio_fx_definition(document, tag->id) : nullptr;
    if (!definition) continue;
    const auto found = std::ranges::find(definition->audio_fx->effects, ref.effect, &AudioEffect::id);
    if (found == definition->audio_fx->effects.end()) continue;
    AudioEffectCopy copy{*found, {}};
    for (const auto& track : document.base_animation_tracks())
      if (track.owner == definition->id && effect_track(track.property, ref.effect)) copy.tracks.push_back(track);
    result.push_back(std::move(copy));
  }
  return result;
}
ActionResult ImageCommands::duplicate_audio_effects(const std::vector<AudioFxSelection>& refs) {
  std::vector<AudioFxSelection> selection;
  return edit_effects(editor_, refs, "Duplicate Audio Effects", [&](Document& d, const Uuid& id, AudioFxChain& chain, std::size_t index) {
    if (chain.effects.size() >= kAudioEffectLimit) return false;
    auto copy = chain.effects[index];
    const auto source = copy.id;
    const auto ids = renew_effect(copy);
    std::vector<AnimationTrack> tracks;
    for (const auto& track : d.base_animation_tracks()) if (track.owner == id && effect_track(track.property, source)) tracks.push_back(track);
    chain.effects.insert(chain.effects.begin() + static_cast<std::ptrdiff_t>(index + 1), copy);
    if (!d.appearance.set_audio_chain(id, chain)) return false;
    for (const auto& track : tracks)
      if (!d.paste_animation_track(track, {id, copied_property(track.property, ids)})) return false;
    for (auto ref : refs) if (ref.effect == source) {
      ref.effect = copy.id;
      selection.push_back(ref);
    }
    return true;
  }, selection);
}
ActionResult ImageCommands::move_audio_effects(const std::vector<AudioFxSelection>& refs, int direction) {
  if (direction != -1 && direction != 1) return {false, "Invalid Audio FX move direction"};
  auto ordered = refs;
  const auto position = [&](const AudioFxSelection& ref) {
    const auto* tag = audio_fx_tag(editor_.session_.document, ref);
    const auto* d = tag ? audio_fx_definition(editor_.session_.document, tag->id) : nullptr;
    return d ? std::ranges::find(d->audio_fx->effects, ref.effect, &AudioEffect::id) - d->audio_fx->effects.begin() : 0;
  };
  std::ranges::stable_sort(ordered, [&](const auto& a, const auto& b) { return direction < 0 ? position(a) < position(b) : position(a) > position(b); });
  return edit_effects(editor_, ordered, "Move Audio Effects", [&](Document&, const Uuid&, AudioFxChain& chain, std::size_t index) {
    if ((direction < 0 && !index) || (direction > 0 && index + 1 == chain.effects.size())) return true;
    const auto next = direction < 0 ? index - 1 : index + 1;
    if (std::ranges::none_of(refs, [&](const auto& ref) { return ref.effect == chain.effects[next].id; }))
      std::swap(chain.effects[index], chain.effects[next]);
    return true;
  });
}
ActionResult ImageCommands::paste_audio_effects(const std::vector<AudioEffectCopy>& copies, const std::vector<Uuid>& owners, const Uuid& before) {
  if (copies.empty()) return {false, "Copy an audio effect first"};
  auto candidate = editor_.session_.document;
  std::vector<Uuid> seen;
  std::vector<std::pair<Uuid, Uuid>> added;
  std::vector<AudioFxSelection> selection;
  for (const auto& ref : targets(editor_, owners.empty() ? audio_fx_owners() : owners)) {
    if (!editable_audio(candidate, ref.owner)) return {false, "Audio clip is locked"};
    const auto* existing = audio_fx_tag(candidate, ref);
    const auto tag = existing ? existing->id : candidate.appearance.add_audio_chain(ref.owner);
    const auto* definition = audio_fx_definition(candidate, tag);
    if (!definition) return {false, "FX Chain is unavailable"};
    const auto id = definition->id;
    if (std::ranges::find(seen, id) != seen.end()) {
      for (const auto& [chain_id, effect] : added)
        if (chain_id == id) selection.push_back({ref.owner, effect, tag});
      continue;
    }
    seen.push_back(id);
    auto chain = *definition->audio_fx;
    for (const auto& source : copies) {
      const auto destination = before.empty() ? chain.effects.end() : std::ranges::find(chain.effects, before, &AudioEffect::id);
      if (!before.empty() && destination == chain.effects.end()) return {false, "Paste target is unavailable"};
      auto copy = source.effect;
      const auto ids = renew_effect(copy);
      chain.effects.insert(destination, copy);
      if (!candidate.appearance.set_audio_chain(id, chain)) return {false, "Audio effect limit reached"};
      for (const auto& track : source.tracks)
        if (!candidate.paste_animation_track(track, {id, copied_property(track.property, ids)})) return {false, "Invalid copied key"};
      added.emplace_back(id, copy.id);
      selection.push_back({ref.owner, copy.id, tag});
    }
  }
  return commit(editor_, std::move(candidate), "Paste Audio Effects", false, std::move(selection));
}
ActionResult ImageCommands::reorder_audio_effect(const AudioFxSelection& ref, const Uuid& before) {
  return transfer_audio_effect(ref, ref, before);
}
ActionResult ImageCommands::transfer_audio_effect(const AudioFxSelection& ref, const AudioFxSelection& target, const Uuid& before, bool copy) {
  auto candidate = editor_.session_.document;
  const auto* source_tag = audio_fx_tag(candidate, ref);
  const auto* target_tag = audio_fx_tag(candidate, target);
  if (!source_tag || !target_tag || !editable_audio(candidate, ref.owner) || !editable_audio(candidate, target.owner))
    return {false, "Audio effect target is unavailable"};
  const auto source_id = source_tag->definition, target_id = target_tag->definition;
  const auto target_chain = target_tag->id;
  auto source = *audio_fx_definition(candidate, source_tag->id)->audio_fx;
  auto destination = *audio_fx_definition(candidate, target_tag->id)->audio_fx;
  const auto found = std::ranges::find(source.effects, ref.effect, &AudioEffect::id);
  if (found == source.effects.end()) return {false, "Audio effect is unavailable"};
  if (!copy && source_id == target_id && before == ref.effect) return {true, {}};
  auto effect = *found;
  CopyIds ids;
  if (copy) ids = renew_effect(effect);
  else {
    source.effects.erase(found);
    if (source_id == target_id) destination = source;
  }
  const auto at = before.empty() ? destination.effects.end() : std::ranges::find(destination.effects, before, &AudioEffect::id);
  if (!before.empty() && at == destination.effects.end()) return {false, "Audio effect destination is unavailable"};
  destination.effects.insert(at, effect);
  if ((!copy && source_id != target_id && !candidate.appearance.set_audio_chain(source_id, std::move(source))) ||
      !candidate.appearance.set_audio_chain(target_id, std::move(destination))) return {false, "Audio effect limit reached"};
  if (copy) {
    for (const auto& item : copy_audio_effects({ref})) for (const auto& track : item.tracks)
      if (!candidate.paste_animation_track(track, {target_id, copied_property(track.property, ids)})) return {false, "Invalid copied key"};
  } else if (source_id != target_id) {
    for (auto& track : candidate.mutable_animation_tracks())
      if (track.owner == source_id && effect_track(track.property, ref.effect)) track.owner = target_id;
  }
  return commit(editor_, std::move(candidate), copy ? "Copy Audio Effect" : "Move Audio Effect", false,
                {{target.owner, effect.id, target_chain}});
}
namespace {
using AudioEdit = std::pair<AnimationPropertyAddress, AnimationValue>;
ActionResult edit_audio_members(EditorCore& editor, const std::vector<AudioEdit>& edits, bool streaming) {
  if (edits.empty()) return {false, "No Audio FX parameter selected"};
  auto candidate = editor.session_.document;
  for (const auto& [address, value] : edits) {
    const auto binding = bind_authored_property(address.property);
    const bool field = address.property.starts_with("effect.") && !binding.ids[1].empty() &&
        audio_effect_definition(candidate, binding.ids[0]) == address.owner;
    if ((!address.property.starts_with("audio_fx.") && !address.property.starts_with("audio_chain.") &&
        !address.property.starts_with("audio_probe.") && !field) || !binding.property ||
        !animation_component_editable(candidate, address)) return {false, "Audio FX parameter is unavailable or locked"};
    const auto* track = candidate.find_base_animation_track(address.owner, address.property);
    if (track ? track->enabled : editor.timeline_.auto_key) {
      if (!candidate.upsert_animation_key(address.owner, address.property, editor.timeline_.current_frame,
          value, editor.timeline_.default_interpolation)) return {false, "Invalid Audio FX key"};
    } else if (!binding.property->accepts(value) || !binding.property->write(binding, candidate, address.owner, value))
      return {false, "Invalid Audio FX parameter"};
  }
  return commit(editor, std::move(candidate), "Edit Audio FX", streaming);
}
}
ActionResult ImageCommands::edit_audio_fx(const std::vector<AnimationPropertyAddress>& addresses, const AnimationValue& value, bool streaming) {
  std::vector<AudioEdit> edits;
  for (const auto& address : addresses) edits.emplace_back(address, value);
  return edit_audio_members(editor_, edits, streaming);
}
ActionResult ImageCommands::apply_audio_chorus_preset(const std::vector<AudioFxSelection>& refs, std::size_t preset) {
  if (preset >= kAudioChorusPresets.size()) return {false, "Unknown Chorus preset"};
  const auto& d = editor_.session_.document;
  const auto& p = kAudioChorusPresets[preset].parameters;
  const auto specs = audio_fx_numbers(AudioEffectKind::chorus);
  std::vector<AudioEdit> edits;
  std::vector<Uuid> seen;
  for (const auto& ref : refs) {
    const auto* tag = audio_fx_tag(d, ref);
    const auto* definition = tag ? audio_fx_definition(d, tag->id) : nullptr;
    if (!definition || !editable_audio(d, ref.owner)) return {false, "Audio clip is unavailable or locked"};
    const auto& effects = definition->audio_fx->effects;
    const auto found = std::ranges::find(effects, ref.effect, &AudioEffect::id);
    if (found == effects.end() || found->kind != AudioEffectKind::chorus) return {false, "Select a Chorus effect"};
    if (std::ranges::find(seen, ref.effect) != seen.end()) continue;
    seen.push_back(ref.effect);
    const auto add = [&](std::string_view member, AnimationValue value) {
      edits.emplace_back(AnimationPropertyAddress{definition->id, audio_effect_address(ref.effect, member)}, std::move(value));
    };
    add("chorus.mode", static_cast<std::int64_t>(p.mode)); add("chorus.voices", p.voices);
    for (std::size_t n = 0; n < kAudioChorusMembers.size(); ++n) add(specs[n].member, p.*kAudioChorusMembers[n]);
  }
  return edit_audio_members(editor_, edits, false);
}
} // namespace vecto::core
