#include "lens_flare_population.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

// Bright Spots (LF-4b): the analysis cells and their candidate lights. Detection runs on
// the GPU (skia_lens_flare_spots.cpp); here every cell is laid out once as a light at
// its centre, seeded by the cell's identity, and the GPU moves, scales, colours or
// hides it per frame.
namespace vecto::core {
namespace {
std::uint64_t mix64(std::uint64_t value) noexcept {
  value += 0x9E3779B97F4A7C15ull;
  value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ull;
  value = (value ^ (value >> 27)) * 0x94D049BB133111EBull;
  return value ^ (value >> 31);
}

std::int32_t cells_along(double length, double cell) noexcept {
  return std::max<std::int32_t>(1, std::int32_t(std::ceil(length / cell - 1e-9)));
}
} // namespace

LensFlareSpotGrid lens_flare_spot_grid(Rect frame, double min_spacing) noexcept {
  LensFlareSpotGrid grid;
  grid.frame = frame;
  if (frame.empty()) return grid;
  const double longest = std::max(frame.width, frame.height);
  double cell = std::max(std::isfinite(min_spacing) ? min_spacing : 0., longest / kLensFlareSpotMaxColumns);
  // Never more than kLensFlareSpotMaxCells candidates (a square frame at the
  // smallest cell holds exactly 256).
  while (std::size_t(cells_along(frame.width, cell)) * std::size_t(cells_along(frame.height, cell)) >
         kLensFlareSpotMaxCells)
    cell *= 1.05;
  grid.cell = cell;
  grid.columns = cells_along(frame.width, cell);
  grid.rows = cells_along(frame.height, cell);
  // 16 texels per cell at the smallest cell, at most 32 for larger ones.
  grid.texel = std::max(longest / (16. * kLensFlareSpotMaxColumns), cell / 32.);
  grid.texels_x = std::max<std::int32_t>(1, std::int32_t(std::ceil(frame.width / grid.texel)));
  grid.texels_y = std::max<std::int32_t>(1, std::int32_t(std::ceil(frame.height / grid.texel)));
  return grid;
}

Point lens_flare_spot_cell_center(const LensFlareSpotGrid& grid, std::int32_t column, std::int32_t row) noexcept {
  // The last column and row may reach past the frame: their centre is the middle of
  // the part inside it.
  const double left = grid.frame.x + column * grid.cell;
  const double top = grid.frame.y + row * grid.cell;
  const double right = std::min(left + grid.cell, grid.frame.x + grid.frame.width);
  const double bottom = std::min(top + grid.cell, grid.frame.y + grid.frame.height);
  return {.5 * (left + right), .5 * (top + bottom)};
}

std::uint64_t lens_flare_spot_identity(const LensFlareSpotGrid& grid, std::int32_t column, std::int32_t row) noexcept {
  const auto layout = (std::uint64_t(std::uint32_t(grid.columns)) << 16) ^ std::uint64_t(std::uint32_t(grid.rows));
  const auto cell = (std::uint64_t(std::uint32_t(row)) << 16) ^ std::uint64_t(std::uint32_t(column));
  return mix64(0x42524947485453ull ^ mix64(layout) ^ (cell * 0x9E3779B97F4A7C15ull));
}

double lens_flare_spot_reach(const LensFlareSpotGrid& grid, double stability) noexcept {
  return .5 * grid.cell * (1. + std::clamp(stability, 0., 1.));
}

double lens_flare_spot_max_scale(double size_by_area) noexcept {
  return 1. + std::clamp(size_by_area, 0., 1.);
}

void layout_lens_flare_spots(EvaluatedLensFlare& flare, const LensFlareSettings& settings, double seconds) {
  LensFlareSpots spots;
  spots.grid = lens_flare_spot_grid(flare.frame, settings.spot_spacing);
  std::vector<LensFlareMember> members;
  members.reserve(std::size_t(spots.grid.columns) * std::size_t(spots.grid.rows));
  for (std::int32_t row = 0; row < spots.grid.rows; ++row)
    for (std::int32_t column = 0; column < spots.grid.columns; ++column) {
      LensFlareMember member;
      member.identity = lens_flare_spot_identity(spots.grid, column, row);
      const auto center = lens_flare_spot_cell_center(spots.grid, column, row);
      member.position = {center.x + settings.offset_x, center.y + settings.offset_y};
      member.color = settings.light_color;
      members.push_back(member);
    }
  flare.instances.clear();
  if (!spots.grid.frame.empty()) layout_population_lights(flare, settings, members, seconds, false);
  flare.spots = std::move(spots);
}
} // namespace vecto::core
