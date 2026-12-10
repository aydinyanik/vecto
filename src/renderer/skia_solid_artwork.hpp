#pragma once
// Rasterizes artwork for the 3D path tracer's artwork planes (the artboard's non-3D
// artwork and other spatial cards) with Ganesh into exportable GPU images.
#include "linux/solid_vulkan_interop.hpp"
#include "vecto/core/document_value_types.hpp"
#include <optional>
#include <string>

namespace vecto::core { struct EvaluatedScene; }
namespace vecto::renderer {
// Longest side of an exported artwork image: the largest Material Output Size (MAT-013).
// Other canvas planes stay within solid::kCanvasArtworkMaxSide by their producer.
inline constexpr unsigned kSolidArtworkMaxSide = 8192;
// Draws `scene` (already reduced to one plane's items) into a width x height image
// with workspace point `origin` at texel (0, 0) and `scale` texels per unit on both
// axes (solid::artwork_raster). Without `background` every artboard background is
// transparent (a card). The image is untagged linear Rec.709 F16, premultiplied, like
// the working surface. UI thread; submits without waiting.
[[nodiscard]] std::optional<linux_platform::ExportedArtwork> render_solid_artwork(
    const core::EvaluatedScene& scene, core::Point origin, double scale, unsigned width, unsigned height,
    bool background, std::string& error, core::AffineTransform artwork_from_world = {});
}
