#pragma once
// The selectable packed point cloud of a camera solve (TRACK-003 T3a-2; motion-tracking.md 11.3):
// the accepted snapshot's landmarks (or a rotation-only solve's directions) packed once per snapshot
// in level-of-detail order (a fixed shuffle: every prefix is an even subsample of the whole cloud),
// each with its solve error and its track. The overlay draws them through the solved camera of the
// displayed frame (its GPU program and point_cloud_device share solved_project's model); picking
// projects them on the CPU once per click. A view aid: nothing of it is authored.
#include "vecto/core/camera_solve.hpp"
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace vecto::core {
struct SolvePointCloud final {
  std::shared_ptr<const CameraSolve> solve;      // the snapshot (its identity keys every cache)
  std::vector<std::array<float, 4>> points;     // solver world x, y, z (directions: unit), solve error px; LOD order
  std::vector<std::uint32_t> tracks;            // per point: its record index in solve->tracks
  std::vector<std::int32_t> point_of_track;     // per solve->tracks record: its point (-1: no landmark)
  [[nodiscard]] std::size_t size() const noexcept { return points.size(); }
};
// Null for a snapshot without landmarks. `omitted` (per solve->tracks record, may be empty): records
// left out, such as the landmarks of tracks deleted since the solve (until the next solve replaces it).
[[nodiscard]] std::shared_ptr<const SolvePointCloud> make_solve_point_cloud(std::shared_ptr<const CameraSolve>,
                                                                           const std::vector<bool>& omitted = {});
// Level of detail: the prefix drawn when one source pixel covers `scale` device pixels. Every point
// down to a density of about one per 6 x 6 device px of the plate (never fewer than 8000).
[[nodiscard]] std::size_t solve_point_cloud_lod(std::size_t points, double source_width, double source_height, double scale) noexcept;
// The error band a point's colour shows: 0 good (at most `warning`), 1 warning (above it), 2 high
// (above `high`); the thresholds are camera_solve_warning_error and camera_solve_high_error.
[[nodiscard]] int solve_point_cloud_band(float error, double warning, double high) noexcept;
} // namespace vecto::core
