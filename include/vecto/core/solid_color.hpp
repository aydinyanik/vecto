#pragma once
// Colors the path tracer transports: 3D material base colors and area light colors,
// validated against the document's 3D rendering space (ColorFamily::rendering_space).
// A reflectance or light tint must lie inside the rendering space's [0,1] cube; the
// rendering space conversion and every edit or key refuse colors outside it rather
// than clipping authored intent.
#include "vecto/color/rgb_space.hpp"
#include "vecto/core/animation_value.hpp"
#include "vecto/core/color.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/rendering_space.hpp"

#include <array>
#include <cmath>
#include <string_view>

namespace vecto::core {
class Document;

// The color's linear RGB in the rendering space.
[[nodiscard]] inline std::array<double, 3> solid_color_rgb(Color value, RenderingSpace space) noexcept {
  const auto linear = color_in_space(value, ColorSpace::linear_srgb);
  return color::transform_rgb(color::rgb_transform(color::LinearRgbSpace::rec709, color::rendering_rgb_space(space)),
                              {linear.red, linear.green, linear.blue});
}
[[nodiscard]] inline bool valid_solid_color(Color value, RenderingSpace space) noexcept {
  if (!valid_color(value)) return false;
  for (const auto channel : solid_color_rgb(value, space))
    if (!std::isfinite(channel) || channel < -1e-6 || channel > 1.000001) return false;
  return true;
}
// The transported color properties: solid and catcher base colors and light colors.
[[nodiscard]] bool rendering_color_property(std::string_view property) noexcept;
// The transported color `property` sets: the color itself, or the color one of its OKLCH
// `.component.*` channels belongs to; empty for every other property.
[[nodiscard]] std::string_view rendering_color_of(std::string_view property) noexcept;
// The display name of a rendering space ("ACEScg", "Linear Rec.2020").
[[nodiscard]] std::string_view rendering_space_label(RenderingSpace space) noexcept;
// False when `value` is a color of a transported color property outside the
// document's rendering space; true for every other property or value.
[[nodiscard]] bool rendering_color_accepted(const Document&, std::string_view property,
                                            const AnimationValue& value) noexcept;
// The rendering-space invariant of authored 3D colors. Every transported color must lie
// inside `space`: its authored base, every whole-color key (enabled or not), and the
// color assembled from the enabled whole-color track (else the base) and the enabled
// OKLCH component tracks at the frame of every component key, exactly as sampling
// assembles it. Keys interpolate in OKLCH, so frames between keys may still leave the
// space; the renderer maps those evaluated values, never authored ones. With `owner`,
// only that owner's colors are checked (one pass over the tracks either way).
[[nodiscard]] bool rendering_colors_fit(const Document&, RenderingSpace space, const Uuid* owner = nullptr);
// The check after an edit of `owner`'s `property` (a base value or a track): true unless
// the property sets a transported color and `owner`'s colors leave the document's
// rendering space.
[[nodiscard]] bool rendering_colors_fit(const Document&, const Uuid& owner, std::string_view property);
}  // namespace vecto::core
