#pragma once
// The raster mapping of an artwork plane, shared by the canvas (PathTracerArtwork) and
// Final output (renderer::OutputPathTracer): the Skia projection, the rounded texture
// extent and the traced plane's UV mapping agree exactly on both axes. A plane's
// texels are a uniform grid of `scale` texels per workspace unit anchored at the
// rectangle's origin; the extent rounds up, so the traced plane is the texel grid's
// own extent (plane_width x plane_height), never the unrounded rectangle stretched.
#include "vecto/core/document_value_types.hpp"
#include <cstddef>
#include <span>
#include <vector>

namespace vecto::solid {
struct ArtworkRaster {
  unsigned width{}, height{};             // Texels (0 x 0: nothing to rasterize).
  double scale{};                         // Texels per workspace unit on both axes.
  double plane_width{}, plane_height{};   // width / scale, height / scale.
};
// `world` at `scale` texels per unit, the scale lowered until no side exceeds
// `max_side` and the base level holds at most `max_texels`.
[[nodiscard]] ArtworkRaster artwork_raster(core::Rect world, double scale, unsigned max_side,
                                           std::size_t max_texels) noexcept;
// Texels of a CanvasTexture level chain (the base level and 2x2-box mips down to 1x1).
[[nodiscard]] std::size_t artwork_chain_texels(unsigned width, unsigned height) noexcept;
// The canvas preview density: about one texel per workspace unit, the longest side
// at most kCanvasArtworkMaxSide.
[[nodiscard]] double canvas_artwork_scale(core::Rect world) noexcept;
// Rasters of `worlds` at the requested `scales` (same order), lowered by one common
// factor until their chains fit `budget` texels. Returns that factor (1: as requested).
double fit_artwork_rasters(std::span<const core::Rect> worlds, std::span<const double> scales, unsigned max_side,
                           std::size_t max_texels, std::size_t budget, std::vector<ArtworkRaster>& rasters);
}
