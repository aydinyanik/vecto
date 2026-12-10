#pragma once
#include "vecto/core/profile_animation.hpp"
#include "vecto/core/halftone_marks.hpp"
#include <array>
#include <string>
#include <type_traits>

namespace vecto::core {
// Characters and Shape Set are glyph sets (halftone_marks.hpp).
enum class HalftoneShape : std::uint8_t {
  circle, triangle, square, diamond, hexagon, custom, characters, shape_set
};
enum class HalftoneChannel : std::uint8_t { luminosity, hue, saturation, red, green, blue, alpha };
inline constexpr std::array<std::string_view, 8> kHalftoneShapes{
    "circle", "triangle", "square", "diamond", "hexagon", "custom", "characters", "shape_set"};
inline constexpr std::array<std::string_view, 8> kHalftoneShapeLabels{
    "Circle", "Triangle", "Square", "Diamond", "Hexagon", "Custom Shape", "Characters", "Shape Set"};
inline constexpr std::array<std::string_view, 7> kHalftoneChannels{
    "luminosity", "hue", "saturation", "red", "green", "blue", "alpha"};
template<class Enum, std::size_t N>
inline std::optional<Enum> halftone_choice(std::string_view name, const std::array<std::string_view, N>& names) {
  const auto found = std::ranges::find(names, name);
  return found == names.end() ? std::nullopt : std::optional{static_cast<Enum>(found - names.begin())};
}
inline std::vector<SplineProfilePoint> default_halftone_remap() {
  return {{make_uuid_v7(), 0, 0, {}, {1.0/3, 1.0/3}},
          {make_uuid_v7(), 1, 1, {-1.0/3, -1.0/3}, {}}};
}
struct HalftoneIntent final {
  // References are structural. Sampling positions are in generator-local space,
  // transformed to document space before resolving the source's processed paint.
  std::optional<Uuid> source{}, custom_shape{};
  HalftoneShape shape{HalftoneShape::circle};
  HalftoneChannel channel{HalftoneChannel::luminosity};
  bool invert{true}, preserve_colors{};
#define VECTO_HALFTONE_NUMBER(M, L, LOW, HIGH, D, I) std::conditional_t<I, std::uint32_t, double> M{D};
#include "vecto/core/halftone_properties.inc"
#undef VECTO_HALFTONE_NUMBER
  std::vector<SplineProfilePoint> remap{default_halftone_remap()};
  // Glyph marks (Characters, Shape Set). Shapes are structural object
  // references in authored order, never keyed.
  std::string characters{kHalftoneDefaultCharacters};
  std::string font_family{kHalftoneDefaultFontFamily};
  std::string font_style{kHalftoneDefaultFontStyle};
  HalftoneGlyphOrder order{HalftoneGlyphOrder::density};
  HalftoneGlyphFit fit{HalftoneGlyphFit::tone};
  std::vector<Uuid> shapes{};
  friend bool operator==(const HalftoneIntent&, const HalftoneIntent&) = default;
};
// Prefix of the Shape Set list edits (core::object_field_source_property
// protocol): "add", "clear", "<uuid>.source" and "<uuid>.remove".
inline constexpr std::string_view kHalftoneShapesPrefix{"halftone.shapes."};
// The whole list as one property value (scripts): comma-separated object IDs.
inline constexpr std::string_view kHalftoneShapesProperty{"halftone.shapes"};
inline std::string halftone_shape_list_text(const std::vector<Uuid>& shapes) {
  std::string text;
  for (const auto& shape : shapes) {
    if (!text.empty()) text += ',';
    text += shape.text();
  }
  return text;
}
// Nullopt unless every entry is a distinct UUIDv7, at most kHalftoneMaxGlyphs.
inline std::optional<std::vector<Uuid>> parse_halftone_shape_list(std::string_view text) {
  std::vector<Uuid> shapes;
  while (!text.empty()) {
    const auto comma = text.find(',');
    auto entry = text.substr(0, comma);
    while (!entry.empty() && entry.front() == ' ') entry.remove_prefix(1);
    while (!entry.empty() && entry.back() == ' ') entry.remove_suffix(1);
    if (!is_uuid_v7(std::string(entry))) return std::nullopt;
    const Uuid shape{std::string(entry)};
    if (std::ranges::find(shapes, shape) != shapes.end() || shapes.size() == kHalftoneMaxGlyphs) return std::nullopt;
    shapes.push_back(shape);
    text = comma == std::string_view::npos ? std::string_view{} : text.substr(comma + 1);
  }
  return shapes;
}
inline bool halftone_uses_glyphs(HalftoneShape shape) noexcept {
  return shape == HalftoneShape::characters || shape == HalftoneShape::shape_set;
}
template<class Intent, class Visitor>
bool visit_halftone_number(Intent& value, std::string_view property, Visitor&& visit) {
#define VECTO_HALFTONE_NUMBER(M, L, LOW, HIGH, D, I) \
  if (property == "halftone." #M) { visit(value.M, double(LOW), double(HIGH)); return true; }
#include "vecto/core/halftone_properties.inc"
#undef VECTO_HALFTONE_NUMBER
  return false;
}
inline bool valid_halftone_intent(const HalftoneIntent& value) {
  if (static_cast<std::size_t>(value.shape) >= kHalftoneShapes.size() ||
      static_cast<std::size_t>(value.channel) >= kHalftoneChannels.size()) return false;
  for (const auto& ref : {value.source, value.custom_shape})
    if (ref && !is_uuid_v7(ref->text())) return false;
  if (halftone_mark_name(value.order).empty() || halftone_mark_name(value.fit).empty() ||
      !valid_halftone_characters(value.characters) || !valid_halftone_font_name(value.font_family, false) ||
      !valid_halftone_font_name(value.font_style, true))
    return false;
  if (value.shapes.size() > kHalftoneMaxGlyphs) return false;
  for (std::size_t i = 0; i < value.shapes.size(); ++i) {
    if (!is_uuid_v7(value.shapes[i].text())) return false;
    for (std::size_t j = 0; j < i; ++j)
      if (value.shapes[j] == value.shapes[i]) return false;
  }
#define VECTO_HALFTONE_NUMBER(M, L, LOW, HIGH, D, I) \
  if (!std::isfinite(double(value.M)) || double(value.M) < LOW || double(value.M) > HIGH) return false;
#include "vecto/core/halftone_properties.inc"
#undef VECTO_HALFTONE_NUMBER
  if (value.remap.size() < 2 || value.remap.size() > 64) return false;
  for (std::size_t i = 0; i < value.remap.size(); ++i) {
    const auto& p = value.remap[i];
    if (!is_uuid_v7(p.id.text()) || !std::isfinite(p.position) || !std::isfinite(p.value) ||
        !std::isfinite(p.in_handle.x) || !std::isfinite(p.in_handle.y) ||
        !std::isfinite(p.out_handle.x) || !std::isfinite(p.out_handle.y)) return false;
    for (std::size_t j = 0; j < i; ++j) if (p.id == value.remap[j].id) return false;
  }
  auto bounded = value.remap;
  bound_sampled_profile(bounded, 0, 1, false, -1);
  return bounded == value.remap;
}
} // namespace vecto::core
