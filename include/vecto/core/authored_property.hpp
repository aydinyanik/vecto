#pragma once

#include "vecto/core/animation.hpp"

#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace vecto::core {

// Samples apply in passes; a property that governs how others of its owner
// apply, or that a later sample may override, uses an earlier pass. Samples
// within a pass keep track order. Modes are primitive grid modes and linking,
// and the force kind, which bounds the force's magnitude. Color components apply
// after the ordinary samples, grouped per owner and color (apply_color_component_samples);
// ranged text follows, because rich-range overrides resolve against the sampled
// font and typography. Sound beat times apply after every other sample and are
// then bounded once per owner. Motion-tracker attach offsets apply after the
// ordinary samples in one batched write per tracker (apply_tracking_track_samples; Enabled uses this pass too).
enum class SamplePass : std::uint8_t { modes, layout_variants, ordinary, color_components, text_ranges, sound_beats, tracking_attach, control };
// Owner-level pass that runs after a sample applied: appearance entries sync the
// legacy base entry and sort ramps (gradient swatches re-sort their sampled stops);
// effect stacks bound their sampled levels.
// Field layers bound their sampled remap profile; an effect's layer also bounds
// its effect stack's levels. Procedural start/end pairs reorder once every sample
// applied (normalize_procedural_ranges). Node graphs normalize their sampled
// noise and bound their profiles once per owner; scalar and force noise owners
// normalize their sampled noise. Noise deformers bound their sampled remap profile;
// owners of native node profiles bound every sampled profile.
enum class SampleFinalize : std::uint8_t {
  none, appearance, effects, field_layer, effect_field_layer, procedural_range, graph, noise, deformer_profile,
  node_profile
};

// One typed record per authored property address (D-D). Animation is the first
// consumer: tracks compile to a descriptor once per shared track version, so
// sampling and application need no string dispatch. An address without a
// descriptor is not animatable.
struct AuthoredProperty final {
  using Read = std::optional<AnimationValue> (*)(const PropertyBinding&, const Document&,
                                                 const Uuid&) noexcept;
  using Write = bool (*)(const PropertyBinding&, Document&, const Uuid&, const AnimationValue&);
  using TypeOf = std::optional<AnimationValueType> (*)(const PropertyBinding&, const Document&,
                                                       const Uuid&) noexcept;
  using NameIndex = std::optional<std::uint32_t> (*)(std::string_view) noexcept;

  // Property address; also the track serializer key. A pattern address marks
  // each embedded UUIDv7 with '*' (transform.prefix.*.rotation) and at most one
  // decimal index without leading zeros with '#' (layout.column.#.size). A '%'
  // segment matches one clone path (physics.clone.%.transform.rotation) and binds
  // it as the next id. A final '$' matches the rest of the address when name_index
  // knows it, and stores the name's position as the binding's index (graph.*.*.$);
  // '$' and '#' exclude each other. An '@' segment matches one text formatting
  // range id (text.range.@.size) and binds it as the next id. '$', '%'
  // and '@' patterns match after all others.
  std::string_view id;
  AnimationValueType type{AnimationValueType::number};
  // Inclusive bounds for number and integer values.
  double minimum{std::numeric_limits<double>::lowest()};
  double maximum{std::numeric_limits<double>::max()};
  // Out-of-range numbers and integers clamp to the bounds instead of being rejected.
  bool clamp{};
  // Holds each key's value until the next key, even for continuous types.
  bool step{};
  // Authored base value; nullopt when the owner does not carry the property.
  Read read{};
  // Writes a value accepted by accepts(); false when the owner does not carry it.
  Write write{};
  // Integer values interpolate and round instead of holding.
  bool tween_integers{};
  SamplePass pass{SamplePass::ordinary};
  // Family data shared accessors need, such as a spec-table entry.
  const void* context{};
  SampleFinalize finalize{SampleFinalize::none};
  // Per-owner value type, for properties whose type comes from authored data (a
  // node-graph socket or native property); type is then unused and write validates.
  TypeOf type_of{};
  // Resolves the '$' name of a pattern address.
  NameIndex name_index{};
  // Plain assignment for decoding, where write also maintains sampling state
  // (a TRS channel sample clears the authored affine); empty when write is one.
  Write store{};
  // Reads and writes state another descriptor or record already serializes (the
  // base fill color is the first fill entry's color); serialized records skip it.
  bool alias{};

  [[nodiscard]] bool accepts(const AnimationValue& value) const noexcept {
    if (type_of) return true;
    switch (type) {
      case AnimationValueType::number: {
        const auto* number = std::get_if<double>(&value);
        return number && std::isfinite(*number) && (clamp || (*number >= minimum && *number <= maximum));
      }
      case AnimationValueType::integer: {
        const auto* integer = std::get_if<std::int64_t>(&value);
        return integer && (clamp || (static_cast<double>(*integer) >= minimum &&
                                     static_cast<double>(*integer) <= maximum));
      }
      case AnimationValueType::boolean: return std::holds_alternative<bool>(value);
      case AnimationValueType::text: return std::holds_alternative<std::string>(value);
      case AnimationValueType::reference: {
        const auto* reference = std::get_if<std::string>(&value);
        return reference && is_uuid_v7(*reference);
      }
      case AnimationValueType::optional_reference: {
        const auto* reference = std::get_if<std::string>(&value);
        return reference && (reference->empty() || is_uuid_v7(*reference));
      }
      case AnimationValueType::color: {
        const auto* color = std::get_if<Color>(&value);
        return color && valid_color(*color);
      }
      default: return false;
    }
  }
  [[nodiscard]] AnimationSamplingRules sampling_rules() const noexcept { return {step, tween_integers}; }
};

// Empty when the address has no descriptor yet. Pattern addresses bind their
// embedded ids; parse once and keep the binding.
[[nodiscard]] PropertyBinding bind_authored_property(std::string_view address) noexcept;

// Canonical descriptor patterns in registry order, with stable process-lifetime
// pointers. Consumers bind real owner/component identities and call read/type_of
// to establish eligibility; patterns alone do not imply an instance exists.
[[nodiscard]] std::span<const AuthoredProperty* const> authored_property_descriptors();

// Reorders sampled procedural start/end pairs (Bend, Spline Effector, Path Field,
// Packing scale and rotation): a pair sampled together swaps when inverted; a
// lone sampled end is held at its unsampled companion.
void normalize_procedural_ranges(Document& document, const std::vector<AnimationSample>& samples);

[[nodiscard]] inline std::optional<AnimationValue> bound_value(
    const PropertyBinding& binding, const Document& document, const Uuid& owner) noexcept {
  return binding.property->read(binding, document, owner);
}
// The owner's value type; nullopt when the owner does not carry the property.
[[nodiscard]] inline std::optional<AnimationValueType> bound_type(
    const PropertyBinding& binding, const Document& document, const Uuid& owner) noexcept {
  const auto& property = *binding.property;
  if (property.type_of) return property.type_of(binding, document, owner);
  return property.read(binding, document, owner) ? std::optional{property.type} : std::nullopt;
}
[[nodiscard]] inline bool assign_bound(const PropertyBinding& binding, Document& document,
                                       const Uuid& owner, const AnimationValue& value) {
  return binding.property->write(binding, document, owner, value);
}
// Decoding: stores an authored value; false when the owner does not carry the
// property or the value is refused or out of bounds.
[[nodiscard]] inline bool store_bound(const PropertyBinding& binding, Document& document,
                                      const Uuid& owner, const AnimationValue& value) {
  const auto& property = *binding.property;
  if (!property.accepts(value)) return false;
  const auto* number = std::get_if<double>(&value);
  const auto* integer = std::get_if<std::int64_t>(&value);
  if (!property.type_of && (number || integer)) {
    const auto bounded = number ? *number : static_cast<double>(*integer);
    if (bounded < property.minimum || bounded > property.maximum) return false;
  }
  return (property.store ? property.store : property.write)(binding, document, owner, value);
}

}  // namespace vecto::core
