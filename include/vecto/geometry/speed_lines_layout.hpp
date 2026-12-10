#pragma once

#include "vecto/core/document_value_types.hpp"
#include "vecto/core/speed_lines.hpp"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace vecto::geometry {

// Per-line Field values. `value` returns the property's resolved value for one
// line, or `base` when no Field drives it. Lines sample at their undisplaced
// anchor: the clear-zone boundary point of their slot (Radial) or their start
// point before Field-driven angle, length and bend (Parallel/Path). Density is
// sampled along the slot axis before layout and Clear Zone along each line.
// `index`/`count` give Index Fields the line's stable slot; Random Fields use
// the same index as their identity.
struct SpeedLinesFieldSampler final {
  std::function<double(std::string_view property, core::Point anchor, std::size_t index, std::size_t count,
                       double base)> value;
  // Properties a Field drives; others skip `value` entirely.
  std::vector<std::string_view> driven;
  [[nodiscard]] bool drives(std::string_view property) const noexcept {
    for (const auto& id : driven) if (id == property) return true;
    return false;
  }
};

struct SpeedLinesLayoutInput final {
  core::Rect frame;                     // Layout-local frame the lines fill.
  std::optional<core::Point> origin;    // Center is relative to this point (default: the frame middle).
  double seconds{};                     // Travel time.
  std::int64_t frame_index{};           // Boil time (whole frames at the document rate).
  std::span<const core::Point> path;    // Along Path guide polyline (layout-local).
  const SpeedLinesFieldSampler* fields{};
  // Drop lines whose bounds miss the frame grown by this margin (negative keeps all).
  double cull_margin{0.};
  // Upper bound for emitted centerline vertices; subdivision coarsens to fit.
  std::size_t max_vertices{1u << 21};
  // Bake Roughness into the vertices (vector output). The FX renderer leaves
  // this off and displaces edges per pixel from SpeedLineVertex::roughness.
  bool roughness_geometry{true};
};

struct SpeedLineVertex final {
  core::Point point;           // Includes the Roughness edge offset.
  double half_width{};
  double along{};              // 0..1 along the line's visible length (Gradient, Fade).
  double distance{};           // Layout units from the full (ungrown, untrimmed) line's start (Roughness noise).
  double roughness{};          // Unbaked Roughness amplitude in layout units (0 when baked).
  friend bool operator==(const SpeedLineVertex&, const SpeedLineVertex&) = default;
};

// One tapered stroke: `count` centerline vertices starting at `first`.
struct SpeedLine final {
  std::uint32_t first{}, count{};
  std::uint32_t id{};          // Stable slot identity (trim runs share it).
  core::Point anchor;          // Field anchor.
  core::Point start;           // First centerline point (input color sample).
  double opacity{1.};          // Line opacity (Line Opacity and its randomness).
  double softness{};           // Edge feather width in layout units (FX only).
  double gradient{};           // Color -> End Color mix at the line's end (0 for Paper lines).
  // Unbaked Roughness noise seeds (0..1024): at rest and for the current Boil hold.
  double noise_seed{}, noise_seed_boil{};
  bool paper{};                // Paper color: Beta Flash spikes/streaks and Uni Flash outlines.
  friend bool operator==(const SpeedLine&, const SpeedLine&) = default;
};

struct SpeedLinesGeometry final {
  std::vector<SpeedLineVertex> vertices;
  std::vector<SpeedLine> lines;            // Draw order.
  // Beta Flash: Color fills the frame outside this closed polygon (drawn first).
  std::vector<core::Point> outside_fill;
  // Uni Flash: Paper fills the inside of this closed polygon.
  std::vector<core::Point> paper_fill;
  double paper_opacity{1.};                // Paper fill opacity (fades in with Grow).
  double fill_opacity{1.};                 // Beta Flash Color fill opacity (fades in with Grow).
  // Lines style: opacity ramps over the first / last fraction of `along`.
  double fade_start{}, fade_end{};
  double noise_boil{};                     // Mix toward noise_seed_boil (0 without Boil).
  bool truncated{};                        // max_vertices coarsened or dropped output.
  friend bool operator==(const SpeedLinesGeometry&, const SpeedLinesGeometry&) = default;
};

[[nodiscard]] SpeedLinesGeometry layout_speed_lines(const core::SpeedLinesSettings&, const SpeedLinesLayoutInput&);

// Closed outline of one line (left side out, right side back) for vector
// output; tips with zero width collapse to one point.
[[nodiscard]] std::vector<core::Point> speed_line_outline(const SpeedLinesGeometry&, const SpeedLine&);

// Clip a closed polygon to an axis-aligned rectangle (Sutherland-Hodgman).
[[nodiscard]] std::vector<core::Point> clip_polygon_to_rect(std::span<const core::Point>, core::Rect);

}  // namespace vecto::geometry
