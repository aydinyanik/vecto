#include "animation_layer_authored_properties.hpp"

#include "vecto/core/document.hpp"

#include <algorithm>
#include <array>

namespace vecto::core {
namespace {

AuthoredProperty weight_property() {
  AuthoredProperty property{kAnimationLayerWeight, AnimationValueType::number, 0.0, 1.0, true};
  property.pass = SamplePass::control;
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* layer = document.find_animation_layer(owner);
    return layer ? std::optional<AnimationValue>{layer->weight} : std::nullopt;
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    return document.set_animation_layer_weight(owner, std::clamp(std::get<double>(value), 0.0, 1.0));
  };
  return property;
}

AuthoredProperty enabled_property() {
  AuthoredProperty property{kAnimationLayerEnabled, AnimationValueType::boolean};
  property.pass = SamplePass::control;
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* layer = document.find_animation_layer(owner);
    return layer ? std::optional<AnimationValue>{layer->enabled} : std::nullopt;
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    return document.set_animation_layer_enabled(owner, std::get<bool>(value));
  };
  return property;
}

// Step mode. Sampled playback writes without rebasing references.
AuthoredProperty blend_property() {
  AuthoredProperty property{kAnimationLayerBlend, AnimationValueType::text};
  property.pass = SamplePass::control;
  property.read = [](const PropertyBinding&, const Document& document,
                     const Uuid& owner) noexcept -> std::optional<AnimationValue> {
    const auto* layer = document.find_animation_layer(owner);
    if (!layer) return std::nullopt;
    return std::optional<AnimationValue>{std::string(animation_layer_blend_name(layer->blend))};
  };
  property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
    const auto blend = parse_animation_layer_blend(std::get<std::string>(value));
    return blend && document.set_animation_layer_blend(owner, *blend, false);
  };
  return property;
}

}  // namespace

std::span<const AuthoredProperty> animation_layer_authored_properties() noexcept {
  static const std::array properties{weight_property(), enabled_property(), blend_property()};
  return properties;
}

}  // namespace vecto::core
