#pragma once
// The camera solve's point cloud overlay (TRACK-003 T3a-2; motion-tracking.md 11.3): the packed
// landmarks of one accepted snapshot as a mesh vertex buffer (four corners per landmark: solver-world
// position, solve error, quad corner) built once, uploaded once per GPU context and drawn through the
// displayed frame's solved camera by a mesh program: rotation, perspective division, the solve's lens
// distortion and the source -> device homography all run on the GPU, so a frame costs no per-point CPU
// work. The selected tracks' rings are a second small buffer, rebuilt only when the selection changes.
// A raster canvas (no GPU) projects the drawn prefix on the CPU with the same model.
//
// A landmark is a ring in its error band's colour over a dark contrast halo, open in the middle: the
// point-track marker of a feature tracked on the shown frame sits inside its landmark's ring, so the
// markers never hide the cloud and the offset between the two shows the reprojection error.
#include "tracking_overlay.hpp"
#include "vecto/core/solve_point_cloud.hpp"
#include <array>
#include <memory>
#include <optional>

class SkCanvas;
namespace vecto::renderer {
struct CanvasBackgroundPalette;
class PointCloudBuffer final {
 public:
  explicit PointCloudBuffer(std::shared_ptr<const core::SolvePointCloud>);
  ~PointCloudBuffer();
  PointCloudBuffer(const PointCloudBuffer&) = delete;
  PointCloudBuffer& operator=(const PointCloudBuffer&) = delete;
  [[nodiscard]] const core::SolvePointCloud& cloud() const noexcept { return *cloud_; }
  [[nodiscard]] const std::shared_ptr<const core::SolvePointCloud>& shared() const noexcept { return cloud_; }
  struct Vertices;
  [[nodiscard]] const Vertices& vertices() const noexcept { return *vertices_; }
 private:
  std::shared_ptr<const core::SolvePointCloud> cloud_;
  std::unique_ptr<Vertices> vertices_; // the CPU vertex buffer (its GPU copies live on the drawing thread)
};
// Draws the view's prefix of the cloud (rings coloured by solve error band over a contrast halo),
// clipped to the plate, and rings the selected tracks' landmarks.
void draw_point_cloud(SkCanvas&, const PointCloudBuffer&, const PointCloudView&, const CanvasBackgroundPalette&, double device_scale);
// Raw (distorted) source px of cloud point `i` in `view` (the GPU program's model on the CPU), none
// behind the camera or beyond the lens model's monotone branch.
[[nodiscard]] std::optional<core::Point> point_cloud_source(const core::SolvePointCloud&, std::size_t i, const PointCloudView&) noexcept;
// The model of every solve overlay on the CPU: raw (distorted) source px of solver-world point `world`
// through `view`'s camera and lens (none behind the camera or beyond the lens's monotone branch), and
// physical device px of a source point through the plate homography.
[[nodiscard]] std::optional<core::Point> solve_view_source(const PointCloudView&, const std::array<double, 3>& world) noexcept;
[[nodiscard]] std::optional<core::Point> solve_view_device(const PointCloudView&, core::Point source) noexcept;
// Physical device px of cloud point `i` in `view`, none when hidden.
[[nodiscard]] std::optional<core::Point> point_cloud_device(const core::SolvePointCloud&, std::size_t i, const PointCloudView&) noexcept;
// Outer radius of a landmark's ring (halo included) in physical device px at `device_scale`.
[[nodiscard]] inline double point_cloud_radius(double device_scale) noexcept { return 5.0 * device_scale; }
} // namespace vecto::renderer
