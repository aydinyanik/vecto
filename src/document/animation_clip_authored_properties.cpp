#include "animation_clip_authored_properties.hpp"

#include "vecto/core/document.hpp"

#include <array>
#include <cmath>

namespace vecto::core {
namespace {

AuthoredProperty blend_property(std::string_view id, bool blend_in) {
  AuthoredProperty property{id, AnimationValueType::number, 0.0, 1000000.0, true};
  property.pass = SamplePass::control;
  if (blend_in) {
    property.read = [](const PropertyBinding&, const Document& document,
                       const Uuid& owner) noexcept -> std::optional<AnimationValue> {
      const auto* clip = document.find_animation_clip(owner);
      return clip ? std::optional<AnimationValue>{clip->blend_in} : std::nullopt;
    };
    property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
      const auto* clip = document.find_animation_clip(owner);
      return clip && document.set_animation_clip_blend(owner, std::get<double>(value), clip->blend_out);
    };
  } else {
    property.read = [](const PropertyBinding&, const Document& document,
                       const Uuid& owner) noexcept -> std::optional<AnimationValue> {
      const auto* clip = document.find_animation_clip(owner);
      return clip ? std::optional<AnimationValue>{clip->blend_out} : std::nullopt;
    };
    property.write = [](const PropertyBinding&, Document& document, const Uuid& owner, const AnimationValue& value) {
      const auto* clip = document.find_animation_clip(owner);
      return clip && document.set_animation_clip_blend(owner, clip->blend_in, std::get<double>(value));
    };
  }
  return property;
}

}  // namespace

std::span<const AuthoredProperty> animation_clip_authored_properties() noexcept {
  static const std::array properties{blend_property(kAnimationClipBlendIn, true),
                                     blend_property(kAnimationClipBlendOut, false)};
  return properties;
}

}  // namespace vecto::core
