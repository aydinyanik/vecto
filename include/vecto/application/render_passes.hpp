#pragma once
// PASS-001: classifies the render passes (AOVs) of a multichannel EXR and plans the
// Render Passes group. Placement defaults only; every result is user-editable.

#include "vecto/core/render_pass_placement.hpp"
#include "vecto/image_io/exr_passes.hpp"

#include <span>
#include <string_view>

namespace vecto::application {

// Cryptomatte layers (ID mattes) are placed hidden with the utility passes.
enum class RenderPassKind { beauty, light, color_filter, utility, cryptomatte };
[[nodiscard]] constexpr std::string_view render_pass_kind_name(RenderPassKind kind) noexcept {
  switch (kind) {
    case RenderPassKind::beauty: return "beauty";
    case RenderPassKind::light: return "light";
    case RenderPassKind::color_filter: return "color_filter";
    case RenderPassKind::utility: return "utility";
    case RenderPassKind::cryptomatte: return "cryptomatte";
  }
  return "utility";
}
// Name patterns of Arnold, Karma/Mantra, Redshift, Cycles and V-Ray; one- and
// two-channel and XYZ passes are utility data. `first` is the file's first pass.
[[nodiscard]] RenderPassKind classify_render_pass(const image_io::ExrPass&, bool first);
// The kind of every pass in `passes`, with pairing applied: a color filter without
// lighting to multiply, and raw lighting without its filter, are utility.
[[nodiscard]] std::vector<RenderPassKind> classify_render_passes(std::span<const image_io::ExrPass> passes);

// Plans the group for `passes` of `source` (an image of the file with its locator,
// original, digest and interpretation set). Light passes are opaque (Alpha Ignore).
// Throws without color passes or with more than 64 passes.
[[nodiscard]] core::RenderPassPlacement plan_render_passes(std::span<const image_io::ExrPass> passes,
                                                           const core::ImageIntent& source);

}  // namespace vecto::application
