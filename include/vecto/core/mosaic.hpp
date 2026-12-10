#pragma once
#include <array>
#include <optional>
#include <string_view>

namespace vecto::core {
enum class MosaicMode { square, triangle, diamond, hexagon, chevron, circle, voronoi };
inline constexpr std::array<std::string_view, 7> mosaic_mode_names{
    "square", "triangle", "diamond", "hexagon", "chevron", "circle", "voronoi"};
inline constexpr std::array<std::string_view, 7> mosaic_mode_labels{
    "Squares", "Triangles", "Diamonds", "Hexagons", "Chevrons", "Circles", "Voronoi"};
std::string_view mosaic_mode_name(MosaicMode) noexcept;
std::optional<MosaicMode> parse_mosaic_mode(std::string_view) noexcept;
struct MosaicSettings final {
  MosaicMode mode{MosaicMode::square};
  double size{24}, gap{0}, rotation{0}, offset_x{0}, offset_y{0}, irregularity{1};
  double evolve{0}, chevron_width{1}, chevron_height{1};
  bool clamp_edges{true};
  bool operator==(const MosaicSettings&) const = default;
};
struct MosaicPatch final {
  std::optional<MosaicMode> mode;
  std::optional<double> size, gap, rotation, offset_x, offset_y, irregularity;
  std::optional<double> evolve, chevron_width, chevron_height;
  std::optional<bool> clamp_edges;
  bool operator==(const MosaicPatch&) const = default;
};
struct MosaicParameter final {
  std::string_view property, label, tooltip;
  double MosaicSettings::* member;
  std::optional<double> MosaicPatch::* patch;
  double minimum, maximum, display_scale;
  std::string_view suffix;
};
inline constexpr std::array<MosaicParameter, 9> kMosaicParameters{{
    {"mosaic.size", "Tile Size", "Tile spacing in owner-local document units. Fields vary the spacing across the image.",
      &MosaicSettings::size, &MosaicPatch::size, 1, 1000, 1, ""},
    {"mosaic.gap", "Gap", "Transparent spacing between tiles as a percentage of Tile Size. Zero joins polygon tiles; circles retain their corner gaps. Fields vary the gap.",
      &MosaicSettings::gap, &MosaicPatch::gap, 0, .95, 100, " %"},
    {"mosaic.rotation", "Rotation", "Rotates the tile layout in degrees around the source origin. Fields vary the angle.",
      &MosaicSettings::rotation, &MosaicPatch::rotation, -3600, 3600, 1, "°"},
    {"mosaic.offset_x", "Offset X", "Moves the tile layout horizontally in owner-local document units. Fields vary the offset.",
      &MosaicSettings::offset_x, &MosaicPatch::offset_x, -1e6, 1e6, 1, ""},
    {"mosaic.offset_y", "Offset Y", "Moves the tile layout vertically in owner-local document units. Fields vary the offset.",
      &MosaicSettings::offset_y, &MosaicPatch::offset_y, -1e6, 1e6, 1, ""},
    {"mosaic.irregularity", "Irregularity", "Voronoi only: moves cell centers from a regular grid into a stable scattered layout. Fields vary the scattering; the pattern does not flicker between frames.",
      &MosaicSettings::irregularity, &MosaicPatch::irregularity, 0, 1, 100, " %"},
    {"mosaic.evolve", "Evolve", "Voronoi only: moves through the same 3D cellular noise Evolution dimension used by Noise. Cells grow, shrink and change neighbors instead of easing between random 2D layouts. Animate this value for motion. Supports Fields.",
      &MosaicSettings::evolve, &MosaicPatch::evolve, -10000, 10000, 1, ""},
    {"mosaic.chevron_width", "Chevron Width", "Chevron only: horizontal tile spacing relative to Tile Size. Lower percentages place chevrons closer together horizontally. Supports animation and Fields.",
      &MosaicSettings::chevron_width, &MosaicPatch::chevron_width, .05, 10, 100, " %"},
    {"mosaic.chevron_height", "Chevron Height", "Chevron only: vertical tile spacing and height relative to Tile Size. Lower percentages pack the chevron rows closer together. Gap still controls transparent spacing. Supports animation and Fields.",
      &MosaicSettings::chevron_height, &MosaicPatch::chevron_height, .05, 10, 100, " %"},
}};
bool mosaic_parameter_applies(const MosaicSettings&, std::string_view) noexcept;
void apply_mosaic_patch(MosaicSettings&, const MosaicPatch&);
bool valid_mosaic(const MosaicSettings&) noexcept;
} // namespace vecto::core
