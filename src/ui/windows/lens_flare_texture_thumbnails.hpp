#pragma once
#include "vecto/core/lens_flare.hpp"
#include <QtGui/QIcon>
#include <QtGui/QImage>
#include <cstddef>

namespace vecto::ui::windows {
// Thumbnails of the built-in Lens Flare textures (LF-5) for the Lens Designer library and
// the texture choices: each generated once on first use with the production generator
// (lens_flare_textures.hpp) at kLensFlareTextureThumbnail pixels. The set is the fixed
// library (28 optical, 12 surface), so the store is bounded. Thumbnails show artwork:
// light on black (optical) or the grey mask (surface), the same in every theme.
inline constexpr int kLensFlareTextureThumbnail = 96;
[[nodiscard]] QImage lens_flare_optical_thumbnail(std::size_t index);
[[nodiscard]] QImage lens_flare_surface_thumbnail(core::LensFlareSurface surface);
[[nodiscard]] QIcon lens_flare_optical_icon(std::size_t index);
[[nodiscard]] QIcon lens_flare_surface_icon(core::LensFlareSurface surface);
} // namespace vecto::ui::windows
