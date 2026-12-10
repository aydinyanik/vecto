#pragma once

#include "vecto/core/lens_flare.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace vecto::core {
// The built-in Lens Flare texture libraries (LF-5). Every texture is original: Vecto
// generates it procedurally from fixed seeds (no image files, no third-party assets),
// so the same index and size always give the same bytes on every machine.
//
// Optical textures (lens_flare_optical_texture_names) are what a Textured element
// draws: square RGBA8 images of radiance centred in the frame, the peak at 1, every
// colour channel stored as sqrt(linear radiance) so dim falloffs keep their precision
// in 8 bits (decode: value * value); alpha is 255.
//
// Lens-surface textures (LensFlareSurface) are greyscale masks of the lens surface for
// the Lens Surface's Library dirt source: one byte per pixel, 0 clean .. 255 fully
// dirty, square and mirror-tileable at the edges the renderer's mirror tiling uses.
struct LensFlareTexturePixels final {
  std::int32_t width{}, height{};
  std::int32_t channels{};  // 4 (optical RGBA8) or 1 (surface mask)
  std::vector<std::uint8_t> bytes;
};

// The resolution the renderer generates optical textures at (they are scaled on the GPU).
inline constexpr std::int32_t kLensFlareOpticalTextureSize = 512;
// Surface masks come in buckets from the frame's stage pixels (the long side), at most this.
inline constexpr std::int32_t kLensFlareSurfaceTextureMaxSize = 2048;

// `size` is clamped to 16..2048 pixels; an index outside the library gives an empty result.
// Generation is deterministic and runs on the calling thread plus up to eight workers.
[[nodiscard]] LensFlareTexturePixels generate_lens_flare_optical_texture(std::size_t index, std::int32_t size);
[[nodiscard]] LensFlareTexturePixels generate_lens_flare_surface_texture(LensFlareSurface surface, std::int32_t size,
                                                                         std::int32_t seed = 1);
// The share of a Moon surface's canvas its disc spans, so the disc's edge stays clear of the canvas's.
inline constexpr double lens_flare_moon_disc = .96;
// A Moon element's surface, RGBA8: albedo, slope across, slope down and horizon, for the renderer
// to light (lens_flare_moon_surface.cpp has the encoding). Runs like the textures above. Setting
// `cancel` from another thread makes it return early with an empty result.
[[nodiscard]] LensFlareTexturePixels generate_lens_flare_moon_surface(std::int32_t size, std::int32_t seed,
                                                                      const std::atomic<bool>* cancel = nullptr);
} // namespace vecto::core
