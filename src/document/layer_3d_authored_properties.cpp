#include "layer_3d_authored_properties.hpp"

#include "vecto/core/layer_3d_intent.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_node_access.hpp"

#include <algorithm>
#include <string>
#include <utility>

namespace vecto::core {
namespace {

template <std::size_t Index>
constexpr AuthoredProperty settings_number_property() {
  constexpr auto& number = kLayer3DNumbers[Index];
  AuthoredProperty property{number.id, AnimationValueType::number, number.minimum, number.maximum, true};
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    if (const auto* stored = find_in<Layer3DIntent>(document, owner))
      return *layer_3d_number_member(*stored, Index);
    return std::nullopt;
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    auto* settings = find_in<Layer3DIntent>(document, owner);
    if (!settings) return false;
    *layer_3d_number_member(*settings, Index) =
        std::clamp(std::get<double>(value), kLayer3DNumbers[Index].minimum, kLayer3DNumbers[Index].maximum);
    return true;
  };
  return property;
}

constexpr AuthoredProperty settings_denoise_property() {
  AuthoredProperty property{kLayer3DDenoise, AnimationValueType::boolean};
  property.step = true;
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    if (const auto* stored = find_in<Layer3DIntent>(document, owner)) return stored->denoise;
    return std::nullopt;
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    auto* settings = find_in<Layer3DIntent>(document, owner);
    if (!settings) return false;
    settings->denoise = std::get<bool>(value);
    return true;
  };
  return property;
}

constexpr AuthoredProperty settings_environment_property() {
  AuthoredProperty property{kLayer3DEnvironment, AnimationValueType::text};
  property.step = true;
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    if (const auto* stored = find_in<Layer3DIntent>(document, owner))
      return std::string(environment_source_name(stored->environment));
    return std::nullopt;
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    const auto parsed = parse_environment_source(std::get<std::string>(value));
    if (!parsed) return false;
    auto* settings = find_in<Layer3DIntent>(document, owner);
    if (!settings) return false;
    settings->environment = *parsed;
    return true;
  };
  return property;
}

constexpr AuthoredProperty settings_shadow_quality_property() {
  AuthoredProperty property{kLayer3DShadowQuality, AnimationValueType::text};
  property.step = true;
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    if (const auto* stored = find_in<Layer3DIntent>(document, owner))
      return std::string(kLayer3DShadowQualities[static_cast<std::size_t>(stored->shadow_quality)]);
    return std::nullopt;
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    const auto found = std::ranges::find(kLayer3DShadowQualities, std::get<std::string>(value));
    if (found == kLayer3DShadowQualities.end()) return false;
    auto* settings = find_in<Layer3DIntent>(document, owner);
    if (!settings) return false;
    settings->shadow_quality = static_cast<Layer3DShadowQuality>(found - kLayer3DShadowQualities.begin());
    return true;
  };
  return property;
}

constexpr AuthoredProperty kLayer3DProperties[]{
    settings_number_property<0>(),
    settings_number_property<1>(),
    settings_number_property<2>(),
    settings_number_property<3>(),
    settings_number_property<4>(),
    settings_number_property<5>(),
    settings_number_property<6>(),
    settings_denoise_property(),
    settings_environment_property(),
    settings_number_property<7>(),
    settings_number_property<8>(),
    settings_shadow_quality_property(),
    settings_number_property<9>(),
};
static_assert(std::size(kLayer3DProperties) == kLayer3DNumbers.size() + 3);

}  // namespace

std::span<const AuthoredProperty> layer_3d_authored_properties() noexcept { return kLayer3DProperties; }

}  // namespace vecto::core
