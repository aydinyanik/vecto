#pragma once
// Object graph image sources (docs/features/procedural-materials.md, section 4.1): Rasterize
// draws the geometry wired into it with its own fills; Object Image draws a document object,
// before (Original) or after (Rendered) its FX. Both are node members of an object's graph,
// never in a stack or an FX Graph.

#include "vecto/core/effect_types.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>

namespace vecto::core {

// Which result of the source object Object Image reads.
enum class ObjectImageStage { original, rendered };
// How Object Image passes the source on: as drawn, or as an opaque grey image of its alpha or
// luminance across the whole frame (for data channels such as Height or Roughness).
enum class ObjectImageChannel { rgba, alpha, luma };

template <class T> inline constexpr auto object_image_enum_names = std::array<std::string_view, 0>{};
template <> inline constexpr auto object_image_enum_names<ObjectImageStage> =
    std::array<std::string_view, 2>{"original", "rendered"};
template <> inline constexpr auto object_image_enum_names<ObjectImageChannel> =
    std::array<std::string_view, 3>{"rgba", "alpha", "luma"};

template <class T> constexpr std::string_view object_image_enum_name(T value) {
  const auto index = static_cast<std::size_t>(value);
  return index < object_image_enum_names<T>.size() ? object_image_enum_names<T>[index] : "";
}
template <class T> constexpr std::optional<T> parse_object_image_enum(std::string_view text) {
  for (std::size_t i = 0; i < object_image_enum_names<T>.size(); ++i)
    if (object_image_enum_names<T>[i] == text) return static_cast<T>(i);
  return std::nullopt;
}

struct ObjectImageSettings final {
#define OBJECT_IMAGE_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "object_image_fields.inc"
#undef OBJECT_IMAGE_FIELD
  friend bool operator==(const ObjectImageSettings&, const ObjectImageSettings&) = default;
};

struct ObjectImagePatch final {
#define OBJECT_IMAGE_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) std::optional<TYPE> MEMBER;
#include "object_image_fields.inc"
#undef OBJECT_IMAGE_FIELD
  friend bool operator==(const ObjectImagePatch&, const ObjectImagePatch&) = default;
};

inline void apply_object_image_patch(ObjectImageSettings& value, const ObjectImagePatch& patch) {
#define OBJECT_IMAGE_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) \
  if (patch.MEMBER) value.MEMBER = *patch.MEMBER;
#include "object_image_fields.inc"
#undef OBJECT_IMAGE_FIELD
}

[[nodiscard]] inline bool valid_object_image(const ObjectImageSettings& value) noexcept {
  return !object_image_enum_name(value.stage).empty() && !object_image_enum_name(value.channel).empty();
}

// Members that draw an image from a source of an object's own graph.
[[nodiscard]] constexpr bool object_graph_source_effect(EffectType type) noexcept {
  return type == EffectType::rasterize || type == EffectType::object_image || type == EffectType::rasterize_attribute;
}
// Members that hold their own fills and strokes (EffectEntry::rasterize_appearance): Rasterize
// draws its geometry into an image with them, Set Appearance marks its geometry to be drawn
// with them in place of the owner's.
[[nodiscard]] constexpr bool graph_appearance_effect(EffectType type) noexcept {
  return type == EffectType::rasterize || type == EffectType::set_appearance;
}
// Members that exist only as nodes of an object's own graph, never in a stack or an FX Graph.
[[nodiscard]] constexpr bool object_graph_only_effect(EffectType type) noexcept {
  return object_graph_source_effect(type) || type == EffectType::set_appearance;
}
// The members of Rasterize nodes (`fx_rasterize`): geometry in, image out. Rasterize draws it
// with its fills, Rasterize Attribute with one of its named attributes.
[[nodiscard]] constexpr bool graph_rasterize_effect(EffectType type) noexcept {
  return type == EffectType::rasterize || type == EffectType::rasterize_attribute;
}

}  // namespace vecto::core
