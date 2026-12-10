#include "vecto/core/procedural_texture.hpp"

#include <cmath>

namespace vecto::core {
namespace {
constexpr std::array<std::string_view, 3> kSlopeModes{"blur", "min", "max"};
constexpr std::array<std::string_view, 2> kBlendModes{"height", "normal"};
constexpr std::array<std::string_view, 15> kHeightOperations{
    "height", "normal", "max", "min", "multiply", "divide", "add", "subtract", "power",
    "screen", "overlay", "soft_light", "hard_light", "difference", "exclusion"};

template<class Enum, std::size_t N>
std::string_view name(Enum value, const std::array<std::string_view, N>& names) {
  const auto index = static_cast<std::size_t>(value);
  return index < names.size() ? names[index] : std::string_view{};
}

template<class Enum, std::size_t N>
std::optional<Enum> parse(std::string_view text, const std::array<std::string_view, N>& names) {
  for (std::size_t i = 0; i < names.size(); ++i) {
    if (names[i] == text) return static_cast<Enum>(i);
  }
  return {};
}

template<class Settings, class Parameters>
bool valid_parameters(const Settings& settings, const Parameters& parameters) {
  for (const auto& parameter : parameters) {
    const double value = settings.*parameter.member;
    if (!std::isfinite(value) || value < parameter.minimum || value > parameter.maximum) return false;
  }
  return true;
}
} // namespace

std::string_view slope_blur_mode_name(SlopeBlurMode value) noexcept {
  return name(value, kSlopeModes);
}

std::optional<SlopeBlurMode> parse_slope_blur_mode(std::string_view text) noexcept {
  return parse<SlopeBlurMode>(text, kSlopeModes);
}

std::string_view texture_blend_mode_name(TextureBlendMode value) noexcept {
  return name(value, kBlendModes);
}

std::optional<TextureBlendMode> parse_texture_blend_mode(std::string_view text) noexcept {
  return parse<TextureBlendMode>(text, kBlendModes);
}

std::string_view height_blend_operation_name(HeightBlendOperation value) noexcept {
  return name(value, kHeightOperations);
}

std::optional<HeightBlendOperation> parse_height_blend_operation(std::string_view text) noexcept {
  return parse<HeightBlendOperation>(text, kHeightOperations);
}

void apply_slope_blur_patch(SlopeBlurSettings& value, const SlopeBlurPatch& patch) {
  if (patch.mode) value.mode = *patch.mode;
  if (patch.edge) value.edge = *patch.edge;
  if (patch.intensity) value.intensity = *patch.intensity;
  if (patch.samples) value.samples = *patch.samples;
}

void apply_texture_blend_patch(TextureBlendSettings& value, const TextureBlendPatch& patch) {
  if (patch.mode) value.mode = *patch.mode;
  if (patch.operation) value.operation = *patch.operation;
  if (patch.convention) value.convention = *patch.convention;
  for (const auto& parameter : kTextureBlendParameters) {
    if (const auto& edit = patch.*parameter.patch) value.*parameter.member = *edit;
  }
}

bool valid_slope_blur(const SlopeBlurSettings& value) noexcept {
  return !slope_blur_mode_name(value.mode).empty() && !raster_transform_edge_name(value.edge).empty() &&
      value.samples >= 1 && value.samples <= 32 && valid_parameters(value, kSlopeBlurParameters);
}

bool valid_texture_blend(const TextureBlendSettings& value) noexcept {
  return !texture_blend_mode_name(value.mode).empty() && !normal_map_enum_name(value.convention).empty() &&
      !height_blend_operation_name(value.operation).empty() && valid_parameters(value, kTextureBlendParameters);
}

} // namespace vecto::core
