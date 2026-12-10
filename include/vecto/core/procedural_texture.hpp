#pragma once

#include "vecto/core/effect_types.hpp"
#include "vecto/core/normal_map.hpp"
#include "vecto/core/raster_transform.hpp"

#include <array>
#include <optional>
#include <string_view>

namespace vecto::core {

enum class SlopeBlurMode { blur, min, max };
enum class TextureBlendMode { height, normal };
enum class HeightBlendOperation {
  height, normal, max, min, multiply, divide, add, subtract, power,
  screen, overlay, soft_light, hard_light, difference, exclusion
};

std::string_view slope_blur_mode_name(SlopeBlurMode) noexcept;
std::optional<SlopeBlurMode> parse_slope_blur_mode(std::string_view) noexcept;
std::string_view texture_blend_mode_name(TextureBlendMode) noexcept;
std::optional<TextureBlendMode> parse_texture_blend_mode(std::string_view) noexcept;
std::string_view height_blend_operation_name(HeightBlendOperation) noexcept;
std::optional<HeightBlendOperation> parse_height_blend_operation(std::string_view) noexcept;

constexpr bool is_procedural_texture(EffectType type) noexcept {
  return type == EffectType::slope_blur || type == EffectType::texture_blend;
}

// The FX source slot shared by the procedural textures and the Stroke FX Pattern fill.
constexpr bool uses_texture_source(EffectType type) noexcept {
  return is_procedural_texture(type) || type == EffectType::stroke;
}

constexpr std::string_view texture_source_property(EffectType type) noexcept {
  if (type == EffectType::stroke) return "stroke.pattern";
  return type == EffectType::slope_blur ? "slope_blur.source" : "texture_blend.source";
}

struct SlopeBlurSettings final {
  SlopeBlurMode mode{SlopeBlurMode::blur};
  RasterTransformEdge edge{RasterTransformEdge::clamp};
  double intensity{12};
  int samples{16};
  friend bool operator==(const SlopeBlurSettings&, const SlopeBlurSettings&) = default;
};

struct SlopeBlurPatch final {
  std::optional<SlopeBlurMode> mode{};
  std::optional<RasterTransformEdge> edge{};
  std::optional<double> intensity{};
  std::optional<int> samples{};
  friend bool operator==(const SlopeBlurPatch&, const SlopeBlurPatch&) = default;
};

struct TextureBlendSettings final {
  TextureBlendMode mode{TextureBlendMode::height};
  HeightBlendOperation operation{HeightBlendOperation::height};
  NormalMapConvention convention{NormalMapConvention::opengl};
  double amount{1};
  double height_offset{};
  double softness{.1};
  double base_strength{1};
  double detail_strength{1};
  friend bool operator==(const TextureBlendSettings&, const TextureBlendSettings&) = default;
};

struct TextureBlendPatch final {
  std::optional<TextureBlendMode> mode{};
  std::optional<HeightBlendOperation> operation{};
  std::optional<NormalMapConvention> convention{};
  std::optional<double> amount{};
  std::optional<double> height_offset{};
  std::optional<double> softness{};
  std::optional<double> base_strength{};
  std::optional<double> detail_strength{};
  friend bool operator==(const TextureBlendPatch&, const TextureBlendPatch&) = default;
};

template<class Settings, class Patch>
struct TextureParameter final {
  std::string_view property;
  std::string_view label;
  double Settings::* member;
  std::optional<double> Patch::* patch;
  double minimum;
  double maximum;
  double neutral;
  double display_scale;
};

inline constexpr std::array<TextureParameter<SlopeBlurSettings, SlopeBlurPatch>, 1> kSlopeBlurParameters{{
    {"slope_blur.intensity", "Intensity", &SlopeBlurSettings::intensity,
        &SlopeBlurPatch::intensity, 0, 1000, 0, 1},
}};

inline constexpr std::array<TextureParameter<TextureBlendSettings, TextureBlendPatch>, 5> kTextureBlendParameters{{
    {"texture_blend.amount", "Amount", &TextureBlendSettings::amount,
        &TextureBlendPatch::amount, 0, 1, 0, 100},
    {"texture_blend.height_offset", "Height Offset", &TextureBlendSettings::height_offset,
        &TextureBlendPatch::height_offset, -1, 1, 0, 100},
    {"texture_blend.softness", "Softness", &TextureBlendSettings::softness,
        &TextureBlendPatch::softness, 0, 1, 0, 100},
    {"texture_blend.base_strength", "Base Strength", &TextureBlendSettings::base_strength,
        &TextureBlendPatch::base_strength, 0, 8, 1, 100},
    {"texture_blend.detail_strength", "Detail Strength", &TextureBlendSettings::detail_strength,
        &TextureBlendPatch::detail_strength, 0, 8, 0, 100},
}};

void apply_slope_blur_patch(SlopeBlurSettings&, const SlopeBlurPatch&);
void apply_texture_blend_patch(TextureBlendSettings&, const TextureBlendPatch&);
[[nodiscard]] bool valid_slope_blur(const SlopeBlurSettings&) noexcept;
[[nodiscard]] bool valid_texture_blend(const TextureBlendSettings&) noexcept;

} // namespace vecto::core
