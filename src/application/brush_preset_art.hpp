#pragma once
#include "vecto/core/brush.hpp"
#include <cstdint>
#include <vector>

// Procedural artwork for the built-in brush presets. Every generator is seeded and
// deterministic, returns unit-height tiles (y in [-0.5, 0.5], x centred on zero)
// and leaves colour to the stroke: shapes carry only alpha, or a grey luminance
// for presets using Tints colourisation.
namespace vecto::core::brush_art {
// Natural media (art brushes)
[[nodiscard]] std::vector<BrushArtShape> dry_brush(std::uint64_t seed);
[[nodiscard]] std::vector<BrushArtShape> sumi_stroke(std::uint64_t seed);
[[nodiscard]] std::vector<BrushArtShape> gouache_flat(std::uint64_t seed);
[[nodiscard]] std::vector<BrushArtShape> brush_swash(std::uint64_t seed);
[[nodiscard]] std::vector<BrushArtShape> charcoal(std::uint64_t seed);
[[nodiscard]] std::vector<BrushArtShape> soft_pastel(std::uint64_t seed);
[[nodiscard]] std::vector<BrushArtShape> crayon(std::uint64_t seed);
[[nodiscard]] std::vector<BrushArtShape> graphite(std::uint64_t seed);
[[nodiscard]] std::vector<BrushArtShape> watercolor(std::uint64_t seed);
// Hand-inked (asymmetric art brushes and hatch stamps with worn edges)
[[nodiscard]] std::vector<BrushArtShape> scratchboard(std::uint64_t seed);
[[nodiscard]] std::vector<BrushArtShape> wood_engraving(std::uint64_t seed);
[[nodiscard]] std::vector<BrushArtShape> quick_scratches(std::uint64_t seed);
[[nodiscard]] std::vector<BrushArtShape> velocity(std::uint64_t seed);
[[nodiscard]] std::vector<BrushArtShape> shaky_liner(std::uint64_t seed);
[[nodiscard]] std::vector<BrushArtShape> nervous_brushpen(std::uint64_t seed);
[[nodiscard]] std::vector<BrushArtShape> hatch_mark(std::uint64_t seed);
[[nodiscard]] std::vector<BrushArtShape> thorn(std::uint64_t seed);
[[nodiscard]] std::vector<BrushArtShape> ink_dash(std::uint64_t seed);
// Directional (art brushes with fixed ends)
[[nodiscard]] std::vector<BrushArtShape> annotation_arrow(std::uint64_t seed);
[[nodiscard]] std::vector<BrushArtShape> flow_connector();
[[nodiscard]] std::vector<BrushArtShape> motion_trail();
[[nodiscard]] std::vector<BrushArtShape> callout_leader();
[[nodiscard]] std::vector<BrushArtShape> spec_redline();
[[nodiscard]] std::vector<BrushArtShape> route_line();
[[nodiscard]] std::vector<BrushArtShape> timeline();
[[nodiscard]] std::vector<BrushArtShape> emphasis_underline(std::uint64_t seed);
[[nodiscard]] std::vector<BrushArtShape> washi_tape(std::uint64_t seed);
[[nodiscard]] std::vector<BrushArtShape> neon_tube();
[[nodiscard]] std::vector<BrushArtShape> circuit_trace();
[[nodiscard]] std::vector<BrushArtShape> burst_accent();
// Stamps (scatter brushes); shapes carry variant groups where noted
[[nodiscard]] std::vector<BrushArtShape> stipple_dot(std::uint64_t seed);
[[nodiscard]] std::vector<BrushArtShape> ink_splat(std::uint64_t seed);
[[nodiscard]] std::vector<BrushArtShape> spray_cluster(std::uint64_t seed);
[[nodiscard]] std::vector<BrushArtShape> bristle_clump(std::uint64_t seed);
[[nodiscard]] std::vector<BrushArtShape> leaf(std::uint64_t seed);
[[nodiscard]] std::vector<BrushArtShape> grass_tuft(std::uint64_t seed);
[[nodiscard]] std::vector<BrushArtShape> confetti_pieces();
[[nodiscard]] std::vector<BrushArtShape> sparkle();
[[nodiscard]] std::vector<BrushArtShape> bokeh_disc(std::uint64_t seed);
// Pattern tiles (pattern brushes); pair each with pattern_spacing for its period
[[nodiscard]] std::vector<BrushArtShape> rounded_dash();
[[nodiscard]] std::vector<BrushArtShape> dot();
[[nodiscard]] std::vector<BrushArtShape> stitch();
[[nodiscard]] std::vector<BrushArtShape> squiggle();
[[nodiscard]] std::vector<BrushArtShape> zigzag();
[[nodiscard]] std::vector<BrushArtShape> loop_doodle();
[[nodiscard]] std::vector<BrushArtShape> marching_dots();
[[nodiscard]] std::vector<BrushArtShape> ribbon_twist();
}  // namespace vecto::core::brush_art
