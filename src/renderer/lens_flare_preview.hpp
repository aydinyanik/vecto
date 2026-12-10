#pragma once
#include "vecto/core/lens_flare.hpp"
#include <cstdint>
#include <vector>

namespace vecto::renderer {
// Lens Flare previews draw on a private GPU context shared by every preview (never
// the CPU raster pipeline); any thread may call them, one frame at a time. Empty
// when no GPU device is available.
//
// A small preview of a Lens Flare (look thumbnails) through the production flare
// shader, framed like a 16:9 artboard with the light upper left, over an opaque
// `plate`. Returns width x height RGBA8 sRGB pixels (opaque).
[[nodiscard]] std::vector<std::uint8_t> render_lens_flare_preview(const core::LensFlareSettings&, int width, int height,
                                                                  core::Color plate);
// The Lens Designer's live preview (LF-2b): the flare of `settings` laid out by the
// production layout (layout_lens_flare at `seconds`) with the light at `light` and
// the frame `frame` (artboard units), added to `background` (width x height RGBA8
// sRGB, opaque; the caller fills it: a plate, a checker or the current frame)
// through the production flare shader. Returns width x height RGBA8 sRGB pixels
// (opaque), or empty on failure. Interactive callers render off the UI thread.
[[nodiscard]] std::vector<std::uint8_t> render_lens_flare_view(const core::LensFlareSettings&, core::Rect frame,
    core::Point light, double seconds, const std::vector<std::uint8_t>& background, int width, int height);
} // namespace vecto::renderer
