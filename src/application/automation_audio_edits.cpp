#include "vecto/core/automation_audio.hpp"
#include "automation_audio_index.hpp"
#include "automation_command_scope.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/image_commands.hpp"
#include "vecto/core/image_intent.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>

// API-030 (docs/slices/API-030-audio-fx.md): one ImageCommands Audio FX command per edit, with the explicit clips and
// FX Chain/effect rows as the command's selection context (the caller's selection is restored and written into the
// step); several native steps (per-target renames, Field layer removals) merge into one; refusals change nothing.
namespace vecto::core {
namespace {
LifecycleRefusal refuse(std::string code, std::string message) { return {std::move(code), std::move(message)}; }

bool same_text(std::string_view a, std::string_view b) {
  return std::ranges::equal(a, b, [](char x, char y) {
    return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y)); });
}
// The value in the member's type: integers must be whole; a mode member also takes its choice label.
std::optional<AnimationValue> typed(const AnimationValue& value, AnimationValueType type,
                                    std::span<const std::string_view> labels) {
  switch (type) {
    case AnimationValueType::number:
      if (const auto* i = std::get_if<std::int64_t>(&value)) return static_cast<double>(*i);
      if (const auto* n = std::get_if<double>(&value); n && std::isfinite(*n)) return *n;
      return std::nullopt;
    case AnimationValueType::integer:
      if (std::holds_alternative<std::int64_t>(value)) return value;
      if (const auto* n = std::get_if<double>(&value); n && std::isfinite(*n) && std::floor(*n) == *n && std::abs(*n) < 9e15)
        return static_cast<std::int64_t>(*n);
      if (const auto* s = std::get_if<std::string>(&value))
        for (std::size_t i = 0; i < labels.size(); ++i)
          if (same_text(*s, labels[i])) return static_cast<std::int64_t>(i);
      return std::nullopt;
    case AnimationValueType::boolean:
      if (std::holds_alternative<bool>(value)) return value;
      return std::nullopt;
    default: return std::nullopt;
  }
}
const AudioMemberSpec* member_spec(const std::vector<AudioMemberSpec>& members, std::string_view member) {
  const auto found = std::ranges::find(members, member, &AudioMemberSpec::member);
  return found == members.end() ? nullptr : &*found;
}
// Every audio component ID of the document's audio clips, to report what a command created.
std::vector<Uuid> audio_ids(const Document& document) {
  std::vector<Uuid> ids;
  for (const auto& image : document.raster.images()) {
    if (!has_audio_stream(image)) continue;
    for (const auto& tag : audio_fx_chains(document, image.id)) {
      ids.push_back(tag);
      for (const auto& effect : audio_fx_definition(document, tag)->audio_fx->effects) {
        ids.push_back(effect.id);
        for (const auto& layer : effect.fields) ids.push_back(layer.id);
      }
    }
    for (const auto& probe : image.audio_probes) ids.push_back(probe.id);
  }
  return ids;
}
unsigned components(AudioEditKind kind) {
  const auto bit = [](AudioComponent c) { return 1u << static_cast<unsigned>(c); };
  switch (kind) {
    case AudioEditKind::add_chain: case AudioEditKind::add_probe: return bit(AudioComponent::clip);
    case AudioEditKind::add_effect: return bit(AudioComponent::clip) | bit(AudioComponent::chain);
    case AudioEditKind::remove_chains: case AudioEditKind::rename_chain: case AudioEditKind::make_unique:
    case AudioEditKind::transfer_chain: return bit(AudioComponent::chain);
    case AudioEditKind::remove_effects: case AudioEditKind::duplicate_effects: case AudioEditKind::move_effects:
    case AudioEditKind::transfer_effect: case AudioEditKind::preset: case AudioEditKind::add_field:
      return bit(AudioComponent::effect);
    case AudioEditKind::set:
      return bit(AudioComponent::chain) | bit(AudioComponent::effect) | bit(AudioComponent::probe) | bit(AudioComponent::layer);
    case AudioEditKind::remove_probes: case AudioEditKind::rename_probes: case AudioEditKind::reorder_probes:
    case AudioEditKind::duplicate_probes: case AudioEditKind::probe_curve: case AudioEditKind::probe_beat_source:
      return bit(AudioComponent::probe);
    case AudioEditKind::remove_fields: return bit(AudioComponent::layer);
  }
  return 0;
}
// The registry address a `set` member names on a component, and its owner.
std::optional<AnimationPropertyAddress> address_of(const AudioRef& ref, std::string_view member) {
  switch (ref.component) {
    case AudioComponent::chain:
      if (member != "enabled") return std::nullopt;
      return AnimationPropertyAddress{ref.owner, audio_chain_address(ref.chain)};
    case AudioComponent::effect: return AnimationPropertyAddress{ref.definition, audio_effect_address(ref.effect, member)};
    case AudioComponent::probe: return AnimationPropertyAddress{ref.owner, audio_probe_address(ref.item, member)};
    case AudioComponent::layer:
      return AnimationPropertyAddress{ref.definition, audio_field_address(ref.effect, ref.item, member)};
    case AudioComponent::clip: return std::nullopt;
  }
  return std::nullopt;
}
}  // namespace

AudioEditReceipt AutomationCommands::edit_audio(const AutomationState& expected, const AudioEditRequest& request) {
  AudioEditReceipt receipt;
  const auto finish = [&](std::optional<LifecycleRefusal> refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  if (request.targets.empty() || request.targets.size() > kAudioTargets)
    return finish(refuse("limit_exceeded", "Name 1 to 64 targets"));
  const auto kind = request.kind;
  const bool single = kind == AudioEditKind::transfer_chain || kind == AudioEditKind::transfer_effect;
  if (single && request.targets.size() != 1) return finish(refuse("invalid_request", "Transfer one chain or effect"));
  if (kind == AudioEditKind::move_effects && request.direction != -1 && request.direction != 1)
    return finish(refuse("invalid_request", "direction is -1 (up) or 1 (down)"));
  if ((kind == AudioEditKind::rename_chain || kind == AudioEditKind::rename_probes) &&
      (request.name.empty() || request.name.size() > 1024))
    return finish(refuse("invalid_value", "Names are 1 to 1024 bytes"));
  if (kind == AudioEditKind::reorder_probes && request.position < 0)
    return finish(refuse("invalid_value", "position is a zero-based index"));
  if (kind == AudioEditKind::transfer_chain && request.linked && !request.copy)
    return finish(refuse("invalid_request", "A linked transfer is a copy"));
  std::optional<AudioEffectKind> effect_kind;
  if (kind == AudioEditKind::add_effect) {
    const auto& kinds = automation_audio_kinds();
    const auto found = std::ranges::find(kinds, request.effect_kind, &AudioKindSpec::token);
    if (found == kinds.end()) return finish(refuse("unknown_kind", "Unknown audio effect kind " + request.effect_kind));
    effect_kind = static_cast<AudioEffectKind>(found - kinds.begin());
  }
  std::optional<std::size_t> preset;
  if (kind == AudioEditKind::preset) {
    for (std::size_t i = 0; i < kAudioChorusPresets.size(); ++i)
      if (same_text(kAudioChorusPresets[i].name, request.preset)) preset = i;
    if (!preset) return finish(refuse("unknown_preset", "Unknown Chorus preset " + request.preset));
  }

  const auto& document = editor_.session_.document;
  const AudioIndex index(document);
  const auto allowed = components(kind);
  std::vector<AudioRef> refs;
  std::vector<AnimationPropertyAddress> addresses;
  std::optional<AnimationValue> value;
  for (const auto& name : request.targets) {
    const auto refused = [&](const char* code) { receipt.refused.push_back({name, request.member, code}); };
    const auto found = index.find(name);
    if (!found) { refused(index.node(name) ? "not_audio" : "not_found"); continue; }
    if (std::ranges::any_of(refs, [&](const AudioRef& r) {
          return r.component == found->component && r.owner == found->owner && r.chain == found->chain &&
              r.effect == found->effect && r.item == found->item; })) { refused("duplicate"); continue; }
    if (!(allowed & (1u << static_cast<unsigned>(found->component)))) { refused("not_applicable"); continue; }
    if (!audio_clip_editable(document, found->owner)) { refused("locked"); continue; }
    if (kind == AudioEditKind::preset || kind == AudioEditKind::add_field) {
      const auto* definition = document.appearance.find_style_definition(found->definition);
      const auto effect = std::ranges::find(definition->audio_fx->effects, found->effect, &AudioEffect::id);
      const auto numbers = audio_fx_numbers(effect->kind);
      if (kind == AudioEditKind::preset ? effect->kind != AudioEffectKind::chorus
                                        : std::ranges::none_of(numbers, [&](const AudioFxNumberSpec& spec) {
                                            return spec.member == request.parameter; })) {
        refused("not_applicable");
        continue;
      }
    }
    if (kind == AudioEditKind::set) {
      const auto address = address_of(*found, request.member);
      const auto binding = address ? bind_authored_property(address->property) : PropertyBinding{};
      const auto current = binding.property ? bound_value(binding, document, address->owner) : std::nullopt;
      if (!current) { refused("not_applicable"); continue; }
      const auto* spec = binding.property;
      std::span<const std::string_view> choices;  // a mode member's labels (one table per member name)
      if (found->component == AudioComponent::probe) {
        if (const auto* m = member_spec(automation_audio_probe_members(), request.member)) choices = m->choices;
      } else if (found->component == AudioComponent::effect) {
        for (const auto& item : automation_audio_kinds())
          if (const auto* m = member_spec(item.members, request.member)) { choices = m->choices; break; }
      }
      const auto typed_value = typed(request.value, spec->type, choices);
      if (!typed_value || (value && *value != *typed_value)) { refused("invalid_value"); continue; }
      // The scrub range bounds every edit, also of descriptors that clamp sampled values.
      const auto* number = std::get_if<double>(&*typed_value);
      const auto* integer = std::get_if<std::int64_t>(&*typed_value);
      const auto scalar = number ? *number : integer ? static_cast<double>(*integer) : 0.;
      if (!spec->accepts(*typed_value) || ((number || integer) && (scalar < spec->minimum || scalar > spec->maximum))) {
        refused("out_of_range");
        continue;
      }
      value = typed_value;
      addresses.push_back(*address);
    }
    refs.push_back(*found);
  }
  if (!receipt.refused.empty())
    return finish(refuse("refused_targets", "One or more targets were refused; nothing changed"));

  // Destinations, `before` anchors and references.
  std::optional<AudioRef> destination, before;
  const auto resolve = [&](const std::string& name, AudioComponent component) -> std::optional<AudioRef> {
    const auto found = index.find(name);
    if (!found || found->component != component) {
      receipt.refused.push_back({name, {}, found ? "not_applicable" : index.node(name) ? "not_audio" : "not_found"});
      return std::nullopt;
    }
    if (!audio_clip_editable(document, found->owner)) { receipt.refused.push_back({name, {}, "locked"}); return std::nullopt; }
    return found;
  };
  if (kind == AudioEditKind::transfer_chain) {
    destination = resolve(request.destination, AudioComponent::clip);
    if (destination && !request.before.empty()) {
      before = resolve(request.before, AudioComponent::chain);
      if (before && before->owner != destination->owner) receipt.refused.push_back({request.before, {}, "not_applicable"});
    }
  } else if (kind == AudioEditKind::transfer_effect) {
    destination = request.destination.empty() ? std::optional{refs.front()} : resolve(request.destination, AudioComponent::chain);
    if (destination && !request.before.empty()) {
      before = resolve(request.before, AudioComponent::effect);
      if (before && before->definition != destination->definition)
        receipt.refused.push_back({request.before, {}, "not_applicable"});
    }
  }
  std::optional<Uuid> reference;
  if ((kind == AudioEditKind::probe_curve || kind == AudioEditKind::probe_beat_source) && !request.reference.empty()) {
    if (!index.node(request.reference)) receipt.refused.push_back({request.reference, {}, "not_found"});
    else {
      const Uuid id{request.reference};
      if (kind == AudioEditKind::probe_curve ? !audio_probe_curve(document, id) : !audio_probe_beat_source(document, id))
        receipt.refused.push_back({request.reference, {}, "wrong_kind"});
      else reference = id;
    }
  }
  Uuid field;
  if (kind == AudioEditKind::add_field) {
    if (!index.node(request.field)) receipt.refused.push_back({request.field, {}, "not_found"});
    else if (!document.find_field(Uuid{request.field})) receipt.refused.push_back({request.field, {}, "wrong_kind"});
    else field = Uuid{request.field};
  }
  if (!receipt.refused.empty())
    return finish(refuse("refused_targets", "A destination or reference was refused; nothing changed"));

  // The command's selection context: the target clips, with chain/effect rows for row commands.
  std::vector<Uuid> clips;
  std::vector<AudioFxSelection> rows;
  for (const auto& ref : refs) {
    if (std::ranges::find(clips, ref.owner) == clips.end()) clips.push_back(ref.owner);
    if (ref.component == AudioComponent::chain || ref.component == AudioComponent::effect)
      rows.push_back({ref.owner, ref.effect, ref.chain});
  }
  const auto row = [](const AudioRef& ref) { return AudioFxSelection{ref.owner, ref.effect, ref.chain}; };
  const auto probe = [](const AudioRef& ref) { return AudioProbeSelection{ref.owner, ref.item}; };
  std::vector<AudioProbeSelection> probes;
  for (const auto& ref : refs) if (ref.component == AudioComponent::probe) probes.push_back(probe(ref));

  const auto before_ids = audio_ids(document);
  auto& images = editor_.images;
  AutomationCommandScope scope(editor_);
  scope.audio_context(clips, rows);
  ActionResult result{true, {}};
  const auto each = [&](const std::function<ActionResult(const AudioRef&)>& run) {
    for (const auto& ref : refs) if (result = run(ref); !result.ok) break;
  };
  switch (kind) {
    case AudioEditKind::add_chain: result = images.add_audio_fx(); break;
    case AudioEditKind::remove_chains: result = images.remove_audio_chains(rows); break;
    case AudioEditKind::rename_chain: each([&](const AudioRef& ref) { return images.rename_audio_fx(row(ref), request.name); }); break;
    case AudioEditKind::make_unique: result = images.make_audio_fx_unique(rows); break;
    case AudioEditKind::transfer_chain:
      result = images.transfer_audio_chain(rows.front(), destination->owner, before ? before->chain : Uuid{},
                                           request.copy, request.linked);
      break;
    case AudioEditKind::add_effect: result = images.add_audio_effect(*effect_kind); break;
    case AudioEditKind::remove_effects: result = images.remove_audio_effects(rows); break;
    case AudioEditKind::duplicate_effects: result = images.duplicate_audio_effects(rows); break;
    case AudioEditKind::move_effects: result = images.move_audio_effects(rows, request.direction); break;
    case AudioEditKind::transfer_effect:
      result = images.transfer_audio_effect(rows.front(), {destination->owner, {}, destination->chain},
                                            before ? before->effect : Uuid{}, request.copy);
      break;
    case AudioEditKind::set: result = images.edit_audio_fx(addresses, *value); break;
    case AudioEditKind::preset: result = images.apply_audio_chorus_preset(rows, *preset); break;
    case AudioEditKind::add_probe: result = images.add_audio_probes(clips); break;
    case AudioEditKind::remove_probes: result = images.remove_audio_probes(probes); break;
    case AudioEditKind::rename_probes: result = images.rename_audio_probes(probes, request.name); break;
    case AudioEditKind::reorder_probes:
      result = images.reorder_audio_probes(probes, static_cast<std::size_t>(request.position));
      break;
    case AudioEditKind::duplicate_probes: result = images.duplicate_audio_probes(probes); break;
    case AudioEditKind::probe_curve: result = images.set_audio_curve(probes, reference); break;
    case AudioEditKind::probe_beat_source: result = images.set_audio_beat_source(probes, reference); break;
    case AudioEditKind::add_field: result = images.add_audio_field(rows, request.parameter, field); break;
    case AudioEditKind::remove_fields:
      each([&](const AudioRef& ref) { return images.remove_audio_field(row(ref), ref.item); });
      break;
  }
  const auto outcome = scope.finish(result.ok);
  if (!result.ok) return finish(refuse("operation_failed", result.message));
  if (kind == AudioEditKind::transfer_effect) receipt.destination_owner = destination->owner;
  for (const auto& id : audio_ids(editor_.session_.document))
    if (std::ranges::find(before_ids, id) == before_ids.end()) receipt.created.push_back(id.text());
  receipt.committed = true;
  receipt.history_recorded = outcome.recorded;
  receipt.label = outcome.label;
  return finish();
}
}  // namespace vecto::core
