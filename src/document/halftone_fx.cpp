#include "vecto/core/halftone_fx.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <cmath>

namespace vecto::core {
bool valid_halftone_characters(std::string_view value) noexcept {
  if (value.size() > kHalftoneMaxCharacterBytes || !valid_utf8(value)) return false;
  for (const auto byte : value)
    if (static_cast<unsigned char>(byte) < 0x20 || byte == 0x7f) return false;
  return true;
}

bool valid_halftone_font_name(std::string_view value, bool allow_empty) noexcept {
  if ((!allow_empty && value.empty()) || value.size() > kHalftoneMaxFontNameBytes || !valid_utf8(value))
    return false;
  for (const auto byte : value)
    if (static_cast<unsigned char>(byte) < 0x20 || byte == 0x7f) return false;
  return true;
}

bool halftone_fx_shape_allowed(HalftoneShape shape) noexcept {
  return static_cast<std::size_t>(shape) < kHalftoneShapes.size() && shape != HalftoneShape::custom;
}

bool halftone_fx_uses_glyphs(const HalftoneFxSettings& value) noexcept {
  return value.shape == HalftoneShape::characters || value.shape == HalftoneShape::shape_set;
}

bool halftone_fx_time_driven(const HalftoneFxSettings& value, bool has_fields) noexcept {
  return halftone_fx_uses_glyphs(value) && value.cycle_rate > 0 && (value.cycle > 0 || has_fields);
}

bool halftone_fx_parameter_applies(const HalftoneFxSettings& value, std::string_view property) noexcept {
  const bool glyphs = halftone_fx_uses_glyphs(value);
  if (property == "halftone.cycle" || property == "halftone.cycle_rate" || property == "halftone.seed" ||
      property == "halftone.order" || property == "halftone.fit")
    return glyphs;
  if (property == "halftone.characters" || property == "halftone.font_family" || property == "halftone.font_style")
    return value.shape == HalftoneShape::characters;
  if (property == kHalftoneFxShapesField) return value.shape == HalftoneShape::shape_set;
  if (property == "halftone.ink") return !value.preserve_colors;
  return true;
}

void apply_halftone_fx_patch(HalftoneFxSettings& value, const HalftoneFxPatch& patch) {
  if (patch.shape) value.shape = *patch.shape;
  if (patch.channel) value.channel = *patch.channel;
  if (patch.grid) value.grid = *patch.grid;
  if (patch.order) value.order = *patch.order;
  if (patch.fit) value.fit = *patch.fit;
  if (patch.invert) value.invert = *patch.invert;
  if (patch.preserve_colors) value.preserve_colors = *patch.preserve_colors;
  if (patch.ink) value.ink = *patch.ink;
  if (patch.seed) value.seed = *patch.seed;
  if (patch.characters) value.characters = *patch.characters;
  if (patch.font_family) value.font_family = *patch.font_family;
  if (patch.font_style) value.font_style = *patch.font_style;
  for (const auto& parameter : kHalftoneFxParameters)
    if (const auto& edit = patch.*parameter.patch) value.*parameter.member = *edit;
}

bool valid_halftone_fx(const HalftoneFxSettings& value) noexcept {
  if (!halftone_fx_shape_allowed(value.shape) ||
      static_cast<std::size_t>(value.channel) >= kHalftoneChannels.size() ||
      halftone_mark_name(value.grid).empty() || halftone_mark_name(value.order).empty() ||
      halftone_mark_name(value.fit).empty() || !valid_color(value.ink))
    return false;
  if (value.seed < 0 || value.seed > kHalftoneFxSeedMax) return false;
  if (!valid_halftone_characters(value.characters) || !valid_halftone_font_name(value.font_family, false) ||
      !valid_halftone_font_name(value.font_style, true))
    return false;
  for (const auto& parameter : kHalftoneFxParameters) {
    const double number = value.*parameter.member;
    if (!std::isfinite(number) || number < parameter.minimum || number > parameter.maximum) return false;
  }
  return true;
}

bool valid_halftone_shape_list(const std::vector<Uuid>& shapes) noexcept {
  if (shapes.size() > kHalftoneMaxGlyphs) return false;
  for (std::size_t index = 0; index < shapes.size(); ++index) {
    if (!is_uuid_v7(shapes[index].text())) return false;
    for (std::size_t other = 0; other < index; ++other)
      if (shapes[other] == shapes[index]) return false;
  }
  return true;
}
} // namespace vecto::core
