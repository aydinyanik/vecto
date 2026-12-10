#pragma once
// Animation layers: document-owned stacks of keyed channels composed over the Base tracks.
// Layer tracks never enter the Base vector, so its consumers keep reading scene-time Base
// data. docs/plans/animation-layers-and-clips.md owns the semantics.
#include "vecto/core/animation.hpp"
#include "vecto/core/document_properties.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

// Control channels live in Base in scene time, owned by the layer, because a layer's
// weight must not depend on the layer it governs.
inline constexpr std::string_view kAnimationLayerPrefix = "animation_layer.";
inline constexpr std::string_view kAnimationLayerWeight = "animation_layer.weight";
inline constexpr std::string_view kAnimationLayerEnabled = "animation_layer.enabled";
inline constexpr std::string_view kAnimationLayerBlend = "animation_layer.blend";

// Additive adds `weight * (sample - reference)` to what is below. Override moves what is below
// towards the sample by `weight`. Override is the only mode that can hold Scale.
enum class AnimationLayerBlend : std::uint8_t { additive, override };

[[nodiscard]] constexpr std::string_view animation_layer_blend_name(AnimationLayerBlend blend) noexcept {
  return blend == AnimationLayerBlend::override ? "override" : "additive";
}
[[nodiscard]] constexpr std::optional<AnimationLayerBlend> parse_animation_layer_blend(std::string_view text) noexcept {
  if (text == "additive") return AnimationLayerBlend::additive;
  if (text == "override") return AnimationLayerBlend::override;
  return std::nullopt;
}

// The property families a mask entry can let through.
inline constexpr std::uint8_t kAnimationLayerPosition = 1;
inline constexpr std::uint8_t kAnimationLayerRotation = 2;
inline constexpr std::uint8_t kAnimationLayerScale = 4;
inline constexpr std::uint8_t kAnimationLayerAllFamilies = 7;

// One object, or one object and everything inside it, and the families the layer holds there.
// An object added later inside a `children` entry is included.
struct AnimationLayerMaskEntry final {
  Uuid owner;
  bool children{true};
  std::uint8_t families{kAnimationLayerAllFamilies};
  friend bool operator==(const AnimationLayerMaskEntry&, const AnimationLayerMaskEntry&) = default;
};

// The value a channel contributes nothing at, captured once when the channel is introduced.
struct AnimationLayerReference final {
  Uuid owner;
  std::string property;
  double value{};
  friend bool operator==(const AnimationLayerReference&, const AnimationLayerReference&) = default;
};

struct AnimationLayer final {
  Uuid id;
  // Only channels of this object and its descendants can be recorded.
  Uuid root;
  std::string name;
  bool enabled{true};
  double weight{1.0};
  AnimationLayerBlend blend{AnimationLayerBlend::additive};
  // What the layer holds. A channel outside it neither records nor plays; its keys are kept.
  std::vector<AnimationLayerMaskEntry> mask;
  std::vector<AnimationLayerReference> references;
  std::vector<AnimationTrack> tracks;
  friend bool operator==(const AnimationLayer&, const AnimationLayer&) = default;
};

// The selected layer (`record`) receives keys for the channels it can hold and refuses every other
// animatable edit. TimelineSession owns these; the Document carries a copy because every keying
// and sampling path already receives one. Never saved, compared or part of undo.
struct AnimationLayerView final {
  std::optional<Uuid> record;
  std::optional<Uuid> solo;
  // The clip whose source Edit Source opened: keys on its channels go into the source.
  std::optional<Uuid> source_clip;
  friend bool operator==(const AnimationLayerView&, const AnimationLayerView&) = default;
};

// A stable identity derived from an owner and a name: the sample identity of a channel without a
// Base track, and the scene-frame copy of a clip track.
[[nodiscard]] Uuid derived_channel_id(const Uuid& owner, std::string_view property) noexcept;

[[nodiscard]] constexpr bool animation_layer_control_property(std::string_view property) noexcept {
  return property.starts_with(kAnimationLayerPrefix);
}

// The family of a channel layers can hold: local position, the authored rotation angle and
// local scale. Zero for everything else.
[[nodiscard]] constexpr std::uint8_t animation_layer_channel_family(std::string_view property) noexcept {
  if (property == kTransformPositionX || property == kTransformPositionY) return kAnimationLayerPosition;
  if (property == kTransformRotation) return kAnimationLayerRotation;
  if (property == kTransformScaleX || property == kTransformScaleY) return kAnimationLayerScale;
  return 0;
}
[[nodiscard]] constexpr bool animation_layer_channel_supported(std::string_view property) noexcept {
  return animation_layer_channel_family(property) != 0;
}

// How an Additive layer composes a channel (owner decision D12). Position and Rotation add the
// sample's difference from the reference: `u + w·(s − r)`. Scale multiplies by the sample over
// the reference: `u · (1 + w·(s / r − 1))`, so a breathing chest keyed 1.0 → 1.05 scales whatever
// arrives by up to 5 %. The runtime mixer's additive tracks use the same rule.
[[nodiscard]] constexpr bool animation_layer_multiplies(std::string_view property) noexcept {
  return animation_layer_channel_family(property) == kAnimationLayerScale;
}
// The effect that changes nothing: 0, or 1 for Scale.
[[nodiscard]] constexpr double animation_layer_additive_identity(std::string_view property) noexcept {
  return animation_layer_multiplies(property) ? 1.0 : 0.0;
}
// A sample's effect measured from its reference; nullopt for Scale measured from 0.
[[nodiscard]] constexpr std::optional<double> animation_layer_additive_effect(std::string_view property, double sample,
                                                                              double reference) noexcept {
  if (!animation_layer_multiplies(property)) return sample - reference;
  if (reference == 0.0) return std::nullopt;
  return sample / reference;
}
// The sample that has `effect` from `reference`.
[[nodiscard]] constexpr double animation_layer_additive_sample(std::string_view property, double effect,
                                                               double reference) noexcept {
  return animation_layer_multiplies(property) ? reference * effect : reference + effect;
}
// `incoming` with `effect` applied at `weight`.
[[nodiscard]] constexpr double animation_layer_additive_apply(std::string_view property, double incoming,
                                                              double effect, double weight) noexcept {
  if (animation_layer_multiplies(property)) return incoming * (1.0 + weight * (effect - 1.0));
  return incoming + weight * effect;
}
// How far the result moves per unit of a sample measured from `reference`, given how far it moves
// per unit of effect; 0 for Scale measured from 0.
[[nodiscard]] constexpr double animation_layer_additive_sample_slope(std::string_view property, double effect_slope,
                                                                     double reference) noexcept {
  if (!animation_layer_multiplies(property)) return effect_slope;
  return reference == 0.0 ? 0.0 : effect_slope / reference;
}

// True for the layer's root and everything inside it.
[[nodiscard]] bool animation_layer_contains(const Document&, const AnimationLayer&, const Uuid& owner) noexcept;

// True when the layer's mask lets this channel through.
[[nodiscard]] bool animation_layer_masks_in(const Document&, const AnimationLayer&, const Uuid& owner,
                                            std::string_view property) noexcept;

// Layers in the order they compose: layers on an outer root first, then stored order within a root.
[[nodiscard]] std::vector<const AnimationLayer*> animation_layer_composition_order(const Document&);

// The next layer down that can take this layer's channels when it is merged: the nearest lower
// layer on the same root or an outer one. nullptr means Base.
[[nodiscard]] const AnimationLayer* animation_layer_merge_target(const Document&, const AnimationLayer&);

// True when the layer is or can become Additive at some frame.
[[nodiscard]] bool animation_layer_may_be_additive(const Document&, const AnimationLayer&) noexcept;

// Whether an edit to this channel becomes a key. A selected layer keys every edit to a channel it
// holds, whatever Auto Key says, so the edit can never fall through to Base.
[[nodiscard]] bool animation_edit_keys(const Document&, const Uuid& owner, std::string_view property, bool auto_key);

// Why `layer` can never hold this channel, whatever its mask: the family, the root or the
// arithmetic. Saved tracks must pass this; masks only silence them.
[[nodiscard]] std::string animation_layer_holdable_refusal(
    const Document&, const AnimationLayer&, const Uuid& owner, std::string_view property);

// Why `layer` cannot record this channel: the refusal above, or its mask; empty when it can.
[[nodiscard]] std::string animation_layer_channel_refusal(
    const Document&, const AnimationLayer&, const Uuid& owner, std::string_view property);

// Why no key can be written through the record target at `frame`; empty when it can.
[[nodiscard]] std::string animation_layer_record_refusal(
    const Document&, const AnimationLayer&, const Uuid& owner, std::string_view property, double frame);

// Why the selected layer refuses this animatable property, whatever the frame; empty when no layer
// is selected, the layer can hold it, or it is not an animation channel (names, structure, a layer's
// own Weight and Enabled). Widgets and handles use this to show a refusal before the edit.
[[nodiscard]] std::string selected_layer_channel_refusal(const Document&, const Uuid& owner, std::string_view property);

// Why an edit to this property cannot go ahead at `frame`: the channel refusal above, or a held
// channel that cannot be solved here because the layer is muted or at zero weight.
[[nodiscard]] std::string selected_layer_edit_refusal(
    const Document&, const Uuid& owner, std::string_view property, double frame);

// Why a command that writes Base (a bake, a path shape, a parameter handle) cannot run while a layer
// is selected; empty otherwise.
[[nodiscard]] std::string selected_layer_base_write_refusal(const Document&);

// The layer's authored settings as they sample at a scene frame.
[[nodiscard]] double animation_layer_weight_at(const Document&, const AnimationLayer&, double frame);
[[nodiscard]] bool animation_layer_enabled_at(const Document&, const AnimationLayer&, double frame);
[[nodiscard]] AnimationLayerBlend animation_layer_blend_at(const Document&, const AnimationLayer&, double frame);

// How an edit through `layer` is solved at `frame`: the value arriving at the layer, and how far
// the final result moves per unit of the layer's effect (its value on Override, its offset on
// Additive, its ratio for Additive Scale: animation_layer_additive_sample_slope converts that to
// a sample). `above` is how much of a change at the layer reaches the result; 0 means a
// full-weight Override above masks the layer here.
struct AnimationLayerSolve final {
  double incoming{};
  double final_value{};
  double slope{};
  double above{1.0};
};
[[nodiscard]] std::optional<AnimationLayerSolve> animation_layer_solve(
    const Document&, const AnimationLayer&, const Uuid& owner, std::string_view property, double frame);

// As above for an edit to Base, or to a clip playing on Base: every layer is above it.
[[nodiscard]] std::optional<AnimationLayerSolve> animation_base_solve(
    const Document&, const Uuid& owner, std::string_view property, double frame);

// The channel's value just after `layer` applies, unclamped; nullptr gives the value arriving
// from Base. Layers above it are left out.
[[nodiscard]] std::optional<double> animation_layer_output(
    const Document&, const AnimationLayer* layer, const Uuid& owner, std::string_view property, double frame);

// The channel's value with every contributing layer applied, clamped to the property's range.
[[nodiscard]] std::optional<double> composed_channel_value(
    const Document&, const Uuid& owner, std::string_view property, double frame);

// True when a layer has a key on this channel, so writing composed values to Base would
// apply the layer twice.
[[nodiscard]] bool animation_channel_has_layers(
    const Document&, const Uuid& owner, std::string_view property) noexcept;

// True when `after` rewrites a Base channel a layer also keys. A bake that did this would
// write composed values to Base and apply the layer a second time.
[[nodiscard]] bool base_rewrites_layered_channel(const Document& before, const Document& after);

// The objects a layer's keys move, each once.
[[nodiscard]] std::vector<Uuid> animation_layer_channel_owners(const AnimationLayer&);

// Folds layer contributions into Base samples. A channel keeps one identity whichever layers
// contribute: its Base track ID, otherwise an ID derived from owner and property.
void compose_animation_layers(const Document&, double frame, std::vector<AnimationSample>& samples,
                              const std::function<bool(const Uuid&)>& include_owner);

}  // namespace vecto::core
