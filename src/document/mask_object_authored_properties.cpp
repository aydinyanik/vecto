#include "mask_object_authored_properties.hpp"

#include "vecto/core/cryptomatte.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_node_access.hpp"
#include "vecto/core/mask_object.hpp"
#include "vecto/core/reference_animation.hpp"

#include <algorithm>
#include <utility>

namespace vecto::core {
namespace {

template <class D>
match_const_t<D, MaskObjectIntent>* mask_in(D& document, const Uuid& owner) noexcept {
  return find_in<MaskObjectIntent>(document, owner);
}

template <class T, T MaskSettings::*Member>
constexpr AuthoredProperty mask_choice(std::string_view id) {
  AuthoredProperty property{id, AnimationValueType::text};
  property.step = true;
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* mask = mask_in(document, owner);
    if (!mask) return std::nullopt;
    return std::string(mask_enum_name(mask->mask.*Member));
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    const auto parsed = parse_mask_enum<T>(std::get<std::string>(value));
    if (!parsed || !mask_in(std::as_const(document), owner)) return false;
    mask_in(document, owner)->mask.*Member = *parsed;
    return true;
  };
  return property;
}

template <double MaskSettings::*Member>
constexpr AuthoredProperty mask_number(std::string_view id, double minimum, double maximum) {
  AuthoredProperty property{id, AnimationValueType::number, minimum, maximum, true};
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* mask = mask_in(document, owner);
    if (!mask) return std::nullopt;
    return mask->mask.*Member;
  };
  property.write = [](const PropertyBinding& binding, Document& document, const Uuid& owner,
                      const AnimationValue& value) {
    if (!mask_in(std::as_const(document), owner)) return false;
    mask_in(document, owner)->mask.*Member =
        std::clamp(std::get<double>(value), binding.property->minimum, binding.property->maximum);
    return true;
  };
  return property;
}

template <bool MaskSettings::*Member>
constexpr AuthoredProperty mask_flag(std::string_view id) {
  AuthoredProperty property{id, AnimationValueType::boolean};
  property.step = true;
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* mask = mask_in(document, owner);
    if (!mask) return std::nullopt;
    return mask->mask.*Member;
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    if (!mask_in(std::as_const(document), owner)) return false;
    mask_in(document, owner)->mask.*Member = std::get<bool>(value);
    return true;
  };
  return property;
}

constexpr AuthoredProperty mask_follow() {
  AuthoredProperty property{kMaskObjectFollow, AnimationValueType::text};
  property.step = true;
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* mask = mask_in(document, owner);
    if (!mask) return std::nullopt;
    return std::string(mask_follow_name(mask->follow));
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    const auto parsed = parse_mask_follow(std::get<std::string>(value));
    if (!parsed || !mask_in(std::as_const(document), owner)) return false;
    mask_in(document, owner)->follow = *parsed;
    return true;
  };
  return property;
}

constexpr AuthoredProperty mask_source() {
  AuthoredProperty property{kMaskObjectSource, AnimationValueType::optional_reference};
  property.step = true;
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* mask = mask_in(document, owner);
    if (!mask) return std::nullopt;
    return optional_reference_value(mask->source);
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    if (!mask_in(std::as_const(document), owner) ||
        !valid_procedural_reference(document, owner, ProceduralReferenceRule::mask_source, value)) return false;
    const auto& text = std::get<std::string>(value);
    mask_in(document, owner)->source = text.empty() ? std::nullopt : std::optional{Uuid{text}};
    return true;
  };
  return property;
}

// The Cryptomatte matte list, keyed as one Step text value.
constexpr AuthoredProperty mask_mattes() {
  AuthoredProperty property{kMaskObjectMattes, AnimationValueType::text};
  property.step = true;
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* mask = mask_in(document, owner);
    if (!mask) return std::nullopt;
    return cryptomatte_matte_text(mask->mattes);
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    if (!mask_in(std::as_const(document), owner)) return false;
    mask_in(document, owner)->mattes = parse_cryptomatte_matte_text(std::get<std::string>(value));
    return true;
  };
  return property;
}

constexpr AuthoredProperty kMaskObjectProperties[]{
    mask_source(),
    mask_choice<MaskOperation, &MaskSettings::operation>(kMaskObjectOperation),
    mask_choice<MaskInterpretation, &MaskSettings::interpretation>(kMaskObjectInterpretation),
    mask_mattes(),
    mask_choice<MaskStage, &MaskSettings::stage>(kMaskObjectStage),
    mask_flag<&MaskSettings::invert>(kMaskObjectInvert),
    mask_flag<&MaskSettings::premultiplied>(kMaskObjectPremultiplied),
    mask_number<&MaskSettings::strength>(kMaskObjectStrength, 0.0, 1.0),
    mask_number<&MaskSettings::feather>(kMaskObjectFeather, 0.0, 10000.0),
    mask_follow(),
};

}  // namespace

std::span<const AuthoredProperty> mask_object_authored_properties() noexcept { return kMaskObjectProperties; }

}  // namespace vecto::core
