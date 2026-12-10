#include "vecto/core/pattern_grid.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <type_traits>

namespace vecto::core {
namespace {
template<auto Member>
constexpr PatternGridProperty parameter(std::string_view id, std::string_view label,
    double minimum, double maximum, double step = 1, std::string_view choices = {}) {
  using T = std::remove_cvref_t<decltype(PatternGridIntent{}.*Member)>;
  return {id, label, minimum, maximum, step, !std::is_floating_point_v<T>, std::is_same_v<T, bool>, choices,
      [](const PatternGridIntent& v) { return static_cast<double>(v.*Member); },
      [](PatternGridIntent& v, double n) { v.*Member = static_cast<T>(n); }};
}
#define GRID(member, label, low, high, ...) parameter<&PatternGridIntent::member>( \
    "primitive.pattern." #member, label, low, high __VA_OPT__(,) __VA_ARGS__)
constexpr auto properties = std::array{
    GRID(mode, "Pattern", 0, 14, 1,
        "Triangular|Diamond|Hexagonal / Honeycomb|Isometric|Rhombic|Kite Grid|Polykite (Hat)|"
        "Octagonal / Truncated Square|Cairo Pentagonal|Brick|Polar / Radial|Voronoi|Trihexagonal|Snub-square|Penrose"),
    GRID(output, "Output", 0, 1, 1, "Shared Edges|Closed Cells"),
    GRID(index_mode, "Index Mode", 0, 3, 1, "Pattern|Tile Type|Orientation|Sequential"),
    GRID(color_groups, "Color Groups", 2, 32),
    GRID(clip, "Boundary", 0, 1, 1, "Clip to Frame|Whole Cells"),
    GRID(size, "Tile Size", 1, 1000000), GRID(aspect, "Tile Aspect", 0.1, 10, 0.01),
    GRID(angle, "Lattice Angle", 10, 170), GRID(rotation, "Pattern Rotation", -36000, 36000),
    GRID(shear, "Shear", -3, 3, 0.01),
    GRID(offset_x, "Origin X", -1000000, 1000000), GRID(offset_y, "Origin Y", -1000000, 1000000),
    GRID(gap_x, "Horizontal Gap", 0, 0.95, 0.01), GRID(gap_y, "Vertical Gap", 0, 0.95, 0.01),
    GRID(constrain_gaps, "Constrain", 0, 1),
    GRID(jitter, "Vertex Variation", 0, 0.45, 0.01), GRID(seed, "Seed", 0, 4294967295.0),
    GRID(truncation, "Corner Cut", 0.01, 0.49, 0.01),
    GRID(bond, "Brick Bond", 0, 6, 1, "Stack|Running|English|Flemish|Basketweave|Herringbone|Custom Rows"),
    GRID(brick_ratio, "Brick Length / Height", 1, 8, 0.05), GRID(stagger, "Row Stagger", 0, 1, 0.01),
    GRID(repeat, "Custom Repeat Rows", 1, 4),
    GRID(row_offset_1, "Row 1 Offset", 0, 1, 0.01), GRID(row_offset_2, "Row 2 Offset", 0, 1, 0.01),
    GRID(row_offset_3, "Row 3 Offset", 0, 1, 0.01), GRID(row_offset_4, "Row 4 Offset", 0, 1, 0.01),
    GRID(radial_lines, "Radial Elements", 0, 2, 1, "Rings + Spokes|Concentric Circles|Spokes"),
    GRID(rings, "Rings", 1, 128), GRID(spokes, "Spokes", 3, 256),
    GRID(inner, "Inner Radius Ratio", 0, 0.99, 0.01), GRID(sweep, "Angular Sweep", 1, 360),
    GRID(growth, "Logarithmic Growth", -8, 8, 0.05), GRID(twist, "Radial Twist", -720, 720),
    GRID(sites, "Voronoi Sites", 2, 512), GRID(distribution, "Site Randomness", 0, 1, 0.01),
    GRID(relaxation, "Relaxation Passes", 0, 6), GRID(depth, "Subdivision Depth", 0, 5),
    GRID(hat_lines, "Hat Detail", 0, 2, 1, "Hat Outlines|Kite Subdivisions|Hats + Kites")};
#undef GRID
}

std::span<const PatternGridProperty> pattern_grid_properties() noexcept { return properties; }
const PatternGridProperty* pattern_grid_property(std::string_view id) noexcept {
  if (!id.starts_with("primitive.pattern.")) return nullptr;
  const auto it = std::ranges::find(properties, id, &PatternGridProperty::id);
  return it == properties.end() ? nullptr : &*it;
}
bool valid_pattern_grid_value(const PatternGridProperty& p, double v) noexcept {
  return std::isfinite(v) && v >= p.minimum && v <= p.maximum && (!p.discrete || std::floor(v) == v);
}
bool valid_pattern_grid(const PatternGridIntent& v) noexcept {
  return std::ranges::all_of(properties, [&](const auto& p) { return valid_pattern_grid_value(p, p.read(v)); });
}
bool pattern_grid_property_visible(std::string_view id, PatternGridMode mode) noexcept {
  if (!id.starts_with("primitive.pattern.")) return true;
  const auto field = id.substr(std::string_view("primitive.pattern.").size());
  if (field == "angle") return mode == PatternGridMode::triangular || mode == PatternGridMode::isometric ||
      mode == PatternGridMode::rhombic || mode == PatternGridMode::diamond;
  if (field == "truncation") return mode == PatternGridMode::octagonal;
  if (field == "bond" || field == "brick_ratio" || field == "stagger" || field == "repeat" ||
      field.starts_with("row_offset_")) return mode == PatternGridMode::brick;
  if (field == "radial_lines" || field == "rings" || field == "spokes" || field == "inner" ||
      field == "sweep" || field == "growth" || field == "twist") return mode == PatternGridMode::polar;
  if (field == "sites" || field == "relaxation" || field == "distribution") return mode == PatternGridMode::voronoi;
  if (field == "depth") return mode == PatternGridMode::hat || mode == PatternGridMode::penrose;
  if (field == "hat_lines") return mode == PatternGridMode::hat;
  if (field == "size") return mode != PatternGridMode::polar && mode != PatternGridMode::voronoi;
  return true;
}

bool pattern_grid_property_visible(std::string_view id, const PatternGridIntent& g) noexcept {
  if (!pattern_grid_property_visible(id, g.mode)) return false;
  if (id == "primitive.pattern.index_mode") return g.output == PatternGridOutput::cells;
  if (id == "primitive.pattern.color_groups")
    return g.output == PatternGridOutput::cells && g.index_mode != PatternGridIndex::sequential;
  if (id == "primitive.pattern.seed") return g.jitter > 0 ||
      (g.mode == PatternGridMode::voronoi && g.distribution > 0);
  if (g.mode == PatternGridMode::brick) {
    if (id.ends_with(".repeat") || id.find(".row_offset_") != std::string_view::npos) {
      if (g.bond != BrickBond::custom) return false;
      if (id.find(".row_offset_") != std::string_view::npos && static_cast<std::uint32_t>(id.back() - '0') > g.repeat) return false;
    }
    if (id.ends_with(".stagger")) return g.bond == BrickBond::running;
  }
  if (g.mode == PatternGridMode::polar) {
    if (id.ends_with(".radial_lines")) return g.output == PatternGridOutput::edges;
    if (g.output == PatternGridOutput::edges) {
      if (id.ends_with(".rings")) return g.radial_lines != RadialGridLines::spokes;
      if (id.ends_with(".spokes")) return g.radial_lines != RadialGridLines::rings;
    }
  }
  return true;
}
} // namespace vecto::core
