#include "vecto/core/animation_layers.hpp"

#include "vecto/core/animation_clip_sheets.hpp"
#include "vecto/core/animation_clips.hpp"

#include "vecto/core/authored_property.hpp"
#include "vecto/core/document.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <unordered_map>
#include <utility>

namespace vecto::core {

// FNV-1a over the owner and property, formatted as a canonical UUIDv7. Sample identities
// are compared and hashed, never parsed for time, so only stability matters.
Uuid derived_channel_id(const Uuid& owner, std::string_view property) noexcept {
  const auto hash = [&](std::uint64_t seed) {
    const auto mix = [&seed](std::string_view text) {
      for (const char c : text) {
        seed ^= static_cast<unsigned char>(c);
        seed *= 0x100000001b3ULL;
      }
    };
    mix(owner.text());
    mix(property);
    return seed;
  };
  const std::uint64_t high = hash(0xcbf29ce484222325ULL);
  const std::uint64_t low = hash(0x84222325cbf29ce4ULL);
  std::array<char, 37> text{};
  std::snprintf(text.data(), text.size(), "%08x-%04x-7%03x-8%03x-%012llx",
                static_cast<unsigned>(high >> 32),
                static_cast<unsigned>((high >> 16) & 0xffff),
                static_cast<unsigned>(high & 0xfff),
                static_cast<unsigned>((low >> 48) & 0xfff),
                static_cast<unsigned long long>(low & 0xffffffffffffULL));
  return Uuid{std::string(text.data())};
}

namespace {

const AnimationLayerReference* find_reference(const AnimationLayer& layer, std::size_t hint,
                                              const AnimationTrack& track) noexcept {
  const auto matches = [&](const AnimationLayerReference& reference) {
    return reference.owner == track.owner && reference.property == track.property;
  };
  // References are kept parallel to tracks, so this is normally the first check.
  if (hint < layer.references.size() && matches(layer.references[hint])) return &layer.references[hint];
  const auto found = std::ranges::find_if(layer.references, matches);
  return found == layer.references.end() ? nullptr : &*found;
}

// Solo is audition: it silences the other layers without changing their authored state.
bool layer_audible(const Document& document, const AnimationLayer& layer, double frame) {
  const auto& solo = document.animation_layer_view().solo;
  if (solo && *solo != layer.id) return false;
  return animation_layer_enabled_at(document, layer, frame);
}

const AnimationTrack* channel_track(const AnimationLayer& layer, const Uuid& owner, std::string_view property,
                                    std::size_t* index = nullptr) noexcept {
  for (std::size_t at = 0; at < layer.tracks.size(); ++at) {
    const auto& track = layer.tracks[at];
    if (track.owner != owner || track.property != property) continue;
    if (index) *index = at;
    return &track;
  }
  return nullptr;
}

// One layer's effect on the value arriving at it; unchanged when it contributes nothing here.
// `gain` receives how far the result moves per unit of the incoming value.
double apply_layer(const Document& document, const AnimationLayer& layer, const Uuid& owner,
                   std::string_view property, double frame, double weight, double incoming, bool* contributed,
                   double* gain = nullptr) {
  if (!animation_layer_masks_in(document, layer, owner, property)) return incoming;
  const bool override_mode = animation_layer_blend_at(document, layer, frame) == AnimationLayerBlend::override;
  // The layer's own keys, as Override values or Additive effects (D12); nullopt where it has none.
  const auto own = [&]() -> std::optional<double> {
    std::size_t index = 0;
    const auto* track = channel_track(layer, owner, property, &index);
    if (!track || !track->enabled || track->keys.empty()) return std::nullopt;
    const auto sampled = sample_track(*track, frame);
    const auto* number = sampled ? std::get_if<double>(&*sampled) : nullptr;
    if (!number) return std::nullopt;
    if (override_mode) return *number;
    const auto* reference = find_reference(layer, index, *track);
    return reference ? animation_layer_additive_effect(property, *number, reference->value) : std::nullopt;
  };
  // Clips on the layer play the channel before its own keys, and blend with them.
  auto value = animation_clip_mixed_value(document, layer.id, owner, property, frame, !override_mode, [&] {
    const auto held = own();
    return held ? *held : (override_mode ? incoming : animation_layer_additive_identity(property));
  });
  if (!value) value = own();
  if (!value) return incoming;
  if (contributed) *contributed = true;
  if (override_mode) {
    if (gain) *gain = 1.0 - weight;
    return incoming + weight * (*value - incoming);
  }
  if (gain && animation_layer_multiplies(property)) *gain = 1.0 + weight * (*value - 1.0);
  return animation_layer_additive_apply(property, incoming, *value, weight);
}

struct StackResult final {
  double value{};
  bool contributed{};
  // Filled when an edited layer is named.
  double incoming_at_edited{};
  double slope_above_edited{1.0};
};

// Applies every audible layer to `value`, in composition order. Unclamped: the range applies
// once, to the final result.
StackResult apply_stack(const Document& document, const std::vector<const AnimationLayer*>& order,
                        const Uuid& owner, std::string_view property, double frame, double value,
                        const AnimationLayer* edited = nullptr, bool edited_base = false) {
  StackResult result{value};
  result.incoming_at_edited = value;
  bool above = edited_base;
  for (const auto* layer : order) {
    if (layer == edited) {
      result.incoming_at_edited = result.value;
      above = true;
    }
    if (!layer_audible(document, *layer, frame)) continue;
    const double weight = animation_layer_weight_at(document, *layer, frame);
    if (weight <= 0.0) continue;
    bool contributed = false;
    double gain = 1.0;
    result.value = apply_layer(document, *layer, owner, property, frame, weight, result.value, &contributed, &gain);
    result.contributed |= contributed;
    // An Override above the edited layer passes on only part of what arrives at it; an Additive
    // Scale above multiplies it (D12).
    if (above && layer != edited) result.slope_above_edited *= gain;
  }
  return result;
}

std::optional<double> base_track_value(const Document& document, const Uuid& owner, std::string_view property,
                                       double frame);

// The channel's input before any layer: clips on Base, its enabled Base track, otherwise the authored value.
std::optional<double> base_channel_value(const Document& document, const Uuid& owner,
                                         std::string_view property, double frame) {
  const auto own = base_track_value(document, owner, property, frame);
  // Clips on Base play the channel before Base's own track does, and blend with it.
  if (const auto mixed = animation_clip_mixed_value(document, std::nullopt, owner, property, frame, false,
                                                    [&] { return own.value_or(0.0); }))
    return mixed;
  return own;
}

// Base's own track, otherwise the authored value; no clips.
std::optional<double> base_track_value(const Document& document, const Uuid& owner, std::string_view property,
                                       double frame) {
  if (const auto* track = document.find_base_animation_track(owner, property); track && track->enabled)
    if (const auto sampled = sample_track(*track, frame))
      if (const auto* value = std::get_if<double>(&*sampled)) return *value;
  if (const auto incoming = document.animation_layer_authored_value(owner, property)) return *incoming;
  const auto authored = animation_base_value(document, owner, property);
  const auto* value = authored ? std::get_if<double>(&*authored) : nullptr;
  return value ? std::optional{*value} : std::nullopt;
}

double clamped_to_binding(const PropertyBinding& binding, double value) noexcept {
  return std::clamp(value, binding.property->minimum, binding.property->maximum);
}

}  // namespace

bool animation_layer_contains(const Document& document, const AnimationLayer& layer, const Uuid& owner) noexcept {
  for (std::optional<Uuid> cursor = owner; cursor; cursor = document.parent_of(*cursor))
    if (*cursor == layer.root) return true;
  return false;
}

bool animation_edit_keys(const Document& document, const Uuid& owner, std::string_view property, bool auto_key) {
  // Edit Source keys every edit to the clip's channels into its source, like a selected layer.
  if (const auto* clip = animation_clip_source_edit(document);
      clip && animation_clip_holds_channel(*clip, property) && animation_clip_binding_for_target(*clip, owner))
    return true;
  const auto* track = document.find_container_animation_track(owner, property);
  if (track) return track->enabled;
  return auto_key || document.animation_layer_record_target(owner, property);
}

bool animation_layer_masks_in(const Document& document, const AnimationLayer& layer, const Uuid& owner,
                              std::string_view property) noexcept {
  const auto family = animation_layer_channel_family(property);
  return std::ranges::any_of(layer.mask, [&](const AnimationLayerMaskEntry& entry) {
    if (!(entry.families & family)) return false;
    if (entry.owner == owner) return true;
    if (!entry.children) return false;
    for (std::optional<Uuid> cursor = document.parent_of(owner); cursor; cursor = document.parent_of(*cursor))
      if (*cursor == entry.owner) return true;
    return false;
  });
}

std::vector<const AnimationLayer*> animation_layer_composition_order(const Document& document) {
  const auto& layers = document.animation_layers();
  std::vector<std::pair<std::size_t, const AnimationLayer*>> ranked;
  ranked.reserve(layers.size());
  for (const auto& layer : layers) {
    std::size_t depth = 0;
    for (auto cursor = document.parent_of(layer.root); cursor; cursor = document.parent_of(*cursor)) ++depth;
    ranked.emplace_back(depth, &layer);
  }
  std::ranges::stable_sort(ranked, {}, &std::pair<std::size_t, const AnimationLayer*>::first);
  std::vector<const AnimationLayer*> order;
  order.reserve(ranked.size());
  for (const auto& entry : ranked) order.push_back(entry.second);
  return order;
}

const AnimationLayer* animation_layer_merge_target(const Document& document, const AnimationLayer& layer) {
  const auto order = animation_layer_composition_order(document);
  const AnimationLayer* target = nullptr;
  for (const auto* candidate : order) {
    if (candidate == &layer) return target;
    // A layer whose root holds this one's root can take its channels; siblings never share them.
    if (animation_layer_contains(document, *candidate, layer.root)) target = candidate;
  }
  return nullptr;
}

bool animation_layer_may_be_additive(const Document& document, const AnimationLayer& layer) noexcept {
  const auto* track = document.find_base_animation_track(layer.id, kAnimationLayerBlend);
  if (!track || !track->enabled || track->keys.empty()) return layer.blend == AnimationLayerBlend::additive;
  return std::ranges::any_of(track->keys, [](const AnimationKey& key) {
    const auto* text = std::get_if<std::string>(&key.value);
    return !text || *text != "override";
  });
}

std::string animation_layer_holdable_refusal(const Document& document, const AnimationLayer& layer,
                                             const Uuid& owner, std::string_view property) {
  const auto named = "Layer \"" + layer.name + "\" ";
  const auto family = animation_layer_channel_family(property);
  if (!family) return named + "holds Position, Rotation and Scale only.";
  if (!animation_layer_contains(document, layer, owner)) return named + "only records its root object and its descendants.";
  return {};
}

std::string animation_layer_channel_refusal(const Document& document, const AnimationLayer& layer,
                                            const Uuid& owner, std::string_view property) {
  if (auto refusal = animation_layer_holdable_refusal(document, layer, owner, property); !refusal.empty())
    return refusal;
  if (!animation_layer_masks_in(document, layer, owner, property))
    return "Layer \"" + layer.name + "\" does not hold this in its Mask. Add it to the Mask in Attributes to record it.";
  return {};
}

std::string animation_layer_record_refusal(const Document& document, const AnimationLayer& layer,
                                           const Uuid& owner, std::string_view property, double frame) {
  if (auto refusal = animation_layer_channel_refusal(document, layer, owner, property); !refusal.empty())
    return refusal;
  const auto named = "Layer \"" + layer.name + "\" ";
  if (!layer_audible(document, layer, frame))
    return named + "is muted here, so an edit cannot be solved for it.";
  if (animation_layer_weight_at(document, layer, frame) <= 0.0)
    return named + "has zero weight here, so an edit cannot be solved for it.";
  if (const auto solve = animation_layer_solve(document, layer, owner, property, frame);
      solve && std::abs(solve->above) <= 1e-9)
    return named + "is covered here by a full-weight Override layer above it, so an edit cannot be solved for it.";
  return {};
}

namespace {
constexpr std::string_view kReturnToBase = " Click the object row, a Base track or Keys: to edit it in Base.";

const AnimationLayer* selected_layer_for_edit(const Document& document, const Uuid& owner, std::string_view property) {
  const auto& record = document.animation_layer_view().record;
  if (!record) return nullptr;
  const auto* layer = document.find_animation_layer(*record);
  // A layer's own Weight and Enabled stay editable; anything not animatable is not a channel.
  if (!layer || document.find_animation_layer(owner) || !animatable_property_type(document, owner, property))
    return nullptr;
  return layer;
}
}  // namespace

std::string selected_layer_channel_refusal(const Document& document, const Uuid& owner, std::string_view property) {
  // Edit Source sends the clip's channels into its source, whatever layer is selected.
  if (const auto* clip = animation_clip_source_edit(document);
      clip && animation_clip_holds_channel(*clip, property) && animation_clip_binding_for_target(*clip, owner))
    return {};
  if (const auto* layer = selected_layer_for_edit(document, owner, property)) {
    auto refusal = animation_layer_channel_refusal(document, *layer, owner, property);
    if (!refusal.empty()) return refusal + std::string(kReturnToBase);
  }
  return animation_clip_channel_refusal(document, owner, property);
}

std::string selected_layer_edit_refusal(const Document& document, const Uuid& owner, std::string_view property, double frame) {
  if (const auto* clip = animation_clip_source_edit(document);
      clip && animation_clip_holds_channel(*clip, property) && animation_clip_binding_for_target(*clip, owner))
    return animation_clip_source_record_refusal(document, *clip, owner, property, frame);
  if (const auto* layer = selected_layer_for_edit(document, owner, property)) {
    auto refusal = animation_layer_record_refusal(document, *layer, owner, property, frame);
    if (!refusal.empty() && !animation_layer_channel_refusal(document, *layer, owner, property).empty())
      refusal += kReturnToBase;
    if (!refusal.empty()) return refusal;
  }
  return animation_clip_record_refusal(document, owner, property, frame);
}

std::string selected_layer_base_write_refusal(const Document& document) {
  const auto& record = document.animation_layer_view().record;
  const auto* layer = record ? document.find_animation_layer(*record) : nullptr;
  if (!layer) return {};
  return "Layer \"" + layer->name + "\" is selected, so this cannot change Base." + std::string(kReturnToBase);
}

double animation_layer_weight_at(const Document& document, const AnimationLayer& layer, double frame) {
  if (const auto* track = document.find_base_animation_track(layer.id, kAnimationLayerWeight); track && track->enabled)
    if (const auto sampled = sample_track(*track, frame))
      if (const auto* value = std::get_if<double>(&*sampled)) return std::clamp(*value, 0.0, 1.0);
  return layer.weight;
}

bool animation_layer_enabled_at(const Document& document, const AnimationLayer& layer, double frame) {
  if (const auto* track = document.find_base_animation_track(layer.id, kAnimationLayerEnabled); track && track->enabled)
    if (const auto sampled = sample_track(*track, frame))
      if (const auto* value = std::get_if<bool>(&*sampled)) return *value;
  return layer.enabled;
}

AnimationLayerBlend animation_layer_blend_at(const Document& document, const AnimationLayer& layer, double frame) {
  if (const auto* track = document.find_base_animation_track(layer.id, kAnimationLayerBlend); track && track->enabled)
    if (const auto sampled = sample_track(*track, frame))
      if (const auto* text = std::get_if<std::string>(&*sampled))
        if (const auto blend = parse_animation_layer_blend(*text)) return *blend;
  return layer.blend;
}

std::optional<AnimationLayerSolve> animation_layer_solve(const Document& document, const AnimationLayer& layer,
                                                         const Uuid& owner, std::string_view property, double frame) {
  const auto incoming = base_channel_value(document, owner, property, frame);
  if (!incoming) return std::nullopt;
  const auto order = animation_layer_composition_order(document);
  const auto stack = apply_stack(document, order, owner, property, frame, *incoming, &layer);
  double slope = animation_layer_weight_at(document, layer, frame) * stack.slope_above_edited;
  // An Additive Scale multiplies what arrives by its ratio (D12).
  if (animation_layer_multiplies(property) &&
      animation_layer_blend_at(document, layer, frame) == AnimationLayerBlend::additive)
    slope *= stack.incoming_at_edited;
  return AnimationLayerSolve{stack.incoming_at_edited, stack.value, slope, stack.slope_above_edited};
}

std::optional<AnimationLayerSolve> animation_base_solve(const Document& document, const Uuid& owner,
                                                        std::string_view property, double frame) {
  const auto incoming = base_channel_value(document, owner, property, frame);
  if (!incoming) return std::nullopt;
  const auto stack = apply_stack(document, animation_layer_composition_order(document), owner, property, frame,
                                 *incoming, nullptr, true);
  return AnimationLayerSolve{*incoming, stack.value, stack.slope_above_edited, stack.slope_above_edited};
}

std::optional<double> animation_layer_output(const Document& document, const AnimationLayer* layer,
                                             const Uuid& owner, std::string_view property, double frame) {
  auto value = base_channel_value(document, owner, property, frame);
  if (!value || !layer) return value;
  for (const auto* entry : animation_layer_composition_order(document)) {
    if (layer_audible(document, *entry, frame)) {
      const double weight = animation_layer_weight_at(document, *entry, frame);
      if (weight > 0.0) *value = apply_layer(document, *entry, owner, property, frame, weight, *value, nullptr);
    }
    if (entry == layer) return value;
  }
  return std::nullopt;
}

std::optional<double> composed_channel_value(const Document& document, const Uuid& owner,
                                             std::string_view property, double frame) {
  const auto incoming = base_channel_value(document, owner, property, frame);
  if (!incoming) return std::nullopt;
  const auto value = apply_stack(document, animation_layer_composition_order(document), owner, property, frame,
                                 *incoming).value;
  if (const auto binding = bind_authored_property(property)) return clamped_to_binding(binding, value);
  return value;
}

bool animation_channel_has_layers(const Document& document, const Uuid& owner, std::string_view property) noexcept {
  for (const auto& clip : document.animation_clips())
    if (animation_clip_drives_channel(document, clip.layer, owner, property)) return true;
  return std::ranges::any_of(document.animation_layers(), [&](const AnimationLayer& layer) {
    return std::ranges::any_of(layer.tracks, [&](const AnimationTrack& track) {
      return track.owner == owner && track.property == property && !track.keys.empty();
    });
  });
}

bool base_rewrites_layered_channel(const Document& before, const Document& after) {
  const auto rewritten = [&](const Uuid& owner, std::string_view property) {
    const auto* old_track = before.find_base_animation_track(owner, property);
    const auto* new_track = after.find_base_animation_track(owner, property);
    if (old_track == new_track) return false;
    return !old_track || !new_track || !(*old_track == *new_track);
  };
  for (const auto& layer : before.animation_layers())
    for (const auto& channel : layer.tracks)
      if (rewritten(channel.owner, channel.property)) return true;
  for (const auto& [owner, property] : animation_clip_channels(before))
    if (rewritten(owner, property)) return true;
  return false;
}

std::vector<Uuid> animation_layer_channel_owners(const AnimationLayer& layer) {
  std::vector<Uuid> owners;
  for (const auto& track : layer.tracks)
    if (std::ranges::find(owners, track.owner) == owners.end()) owners.push_back(track.owner);
  return owners;
}

void compose_animation_layers(const Document& document, double frame, std::vector<AnimationSample>& samples,
                              const std::function<bool(const Uuid&)>& include_owner) {
  const auto& layers = document.animation_layers();
  const bool clips = !document.animation_clips().empty();
  if (!clips && std::ranges::all_of(layers, [](const AnimationLayer& layer) { return layer.tracks.empty(); })) return;
  const auto order = animation_layer_composition_order(document);
  // Sample positions by identity, built only once a layer or clip actually contributes.
  std::unordered_map<Uuid, std::size_t> positions;
  bool positions_ready = false;
  const auto ensure_positions = [&] {
    if (positions_ready) return;
    positions_ready = true;
    positions.reserve(samples.size());
    for (std::size_t index = 0; index < samples.size(); ++index) positions.try_emplace(samples[index].track, index);
  };
  // Each channel composes once, through the whole stack, however many layers and clips hold it.
  std::vector<std::pair<Uuid, std::string>> channels;
  for (const auto* layer : order)
    for (const auto& track : layer->tracks) {
      if (track.keys.empty()) continue;
      auto channel = std::pair<Uuid, std::string>{track.owner, track.property};
      if (std::ranges::find(channels, channel) == channels.end()) channels.push_back(std::move(channel));
    }
  if (clips)
    for (auto& channel : animation_clip_channels(document))
      if (std::ranges::find(channels, channel) == channels.end()) channels.push_back(std::move(channel));
  for (const auto& [owner, property] : channels) {
    if (include_owner && !include_owner(owner)) continue;
    if (clips && !document.contains_node(owner)) continue;
    const auto binding = bind_authored_property(property);
    if (!binding) continue;
    ensure_positions();
    const auto* base = document.find_base_animation_track(owner, property);
    const Uuid identity = base ? base->id : derived_channel_id(owner, property);
    const auto found = positions.find(identity);
    if (!animation_layer_channel_supported(property)) {
      // Only Base clips hold it; no layer composes it.
      if (binding.property->pass == SamplePass::control) continue;
      const auto value = animation_clip_base_channel_value(document, owner, property, frame,
                                                           [&]() -> std::optional<AnimationValue> {
        if (found != positions.end()) return samples[found->second].value;
        if (base && base->enabled && !base->keys.empty()) return std::nullopt;
        return animation_base_value(document, owner, property);
      });
      if (!value) continue;
      if (found != positions.end()) {
        samples[found->second].value = *value;
        continue;
      }
      positions.emplace(identity, samples.size());
      samples.push_back({identity, owner, property, *value, binding, true});
      continue;
    }
    std::optional<double> incoming;
    bool from_clip = false;
    const auto own = [&]() -> std::optional<double> {
      if (found != positions.end()) return std::get<double>(samples[found->second].value);
      return base_track_value(document, owner, property, frame);
    };
    if (clips) {
      const auto held = own();
      incoming = animation_clip_mixed_value(document, std::nullopt, owner, property, frame, false,
                                            [&] { return held.value_or(0.0); });
      from_clip = incoming.has_value();
      if (!incoming) incoming = held;
    } else {
      incoming = own();
    }
    if (!incoming) continue;
    const auto stack = apply_stack(document, order, owner, property, frame, *incoming);
    if (!stack.contributed && !from_clip) continue;
    const double value = clamped_to_binding(binding, stack.value);
    if (found != positions.end()) {
      samples[found->second].value = value;
      continue;
    }
    positions.emplace(identity, samples.size());
    samples.push_back({identity, owner, property, value, binding, true});
  }
  if (clips) append_animation_clip_sheet_samples(document, frame, samples, include_owner);
}

}  // namespace vecto::core
