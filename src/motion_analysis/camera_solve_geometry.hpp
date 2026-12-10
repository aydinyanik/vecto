#pragma once
// Robust multi-view geometry of the camera solver (OpenCV five-point essential, homography and PnP
// RANSAC; Eigen DLT triangulation and rotation alignment). Coordinates are ideal normalised image
// coordinates unless stated; thresholds are given in source pixels with the focal length in px.
#include "camera_solve_model.hpp"
#include <Eigen/Core>
#include <optional>
#include <stop_token>
#include <vector>

namespace vecto::motion_analysis {
// Two-view model diagnosis (spec 11.3 step 2): essential matrix against homography by GRIC, and the
// rotation-compensated parallax of the essential inliers.
struct TwoView final {
  bool essential{};               // a usable essential matrix and pose
  Eigen::Matrix3d rotation = Eigen::Matrix3d::Identity();
  Eigen::Vector3d translation = Eigen::Vector3d::Zero(); // unit length
  std::vector<std::uint32_t> inliers;                    // indices of the correspondences in front of both cameras
  std::size_t essential_inliers{}, homography_inliers{};
  double gric_essential{}, gric_homography{};
  double parallax{};                                     // median rotation-compensated ray angle, degrees
  double transfer{};                                     // median homography transfer error of its inliers, px
  [[nodiscard]] bool homography_preferred() const noexcept { return gric_homography <= gric_essential; }
};
[[nodiscard]] TwoView two_view(const std::vector<Eigen::Vector2d>& a, const std::vector<Eigen::Vector2d>& b, double focal_px,
                               double threshold_px);
// Linear N-view triangulation (DLT) from normalised observations and world -> camera poses.
[[nodiscard]] std::optional<Eigen::Vector3d> triangulate(const std::vector<const SolvePose*>& poses,
                                                         const std::vector<Eigen::Vector2d>& normalised);
struct PnP final {
  bool ok{};
  Eigen::Matrix3d rotation = Eigen::Matrix3d::Identity();
  Eigen::Vector3d translation = Eigen::Vector3d::Zero();
  std::size_t inliers{};
  std::vector<std::uint32_t> inlier_indices; // the RANSAC inliers (indices into the input), which drive the pose refinement
};
// Robust camera registration from landmarks and their normalised observations.
[[nodiscard]] PnP solve_pnp(const std::vector<Eigen::Vector3d>& world, const std::vector<Eigen::Vector2d>& normalised,
                            double focal_px, double threshold_px);
// Pure rotation between two frames (rotation-only solve): R with ray_b ~ R ray_a, RANSAC over two-ray
// samples then a weighted Kabsch fit of the inliers; none with fewer than `minimum` inliers.
struct Rotation final { Eigen::Matrix3d rotation = Eigen::Matrix3d::Identity(); std::size_t inliers{}; };
// The rotation taking world directions `from` onto the rays of normalised observations `to` (the
// same RANSAC and Kabsch fit): a rotation-only camera's registration.
[[nodiscard]] std::optional<Rotation> align_rays(const std::vector<Eigen::Vector3d>& from, const std::vector<Eigen::Vector2d>& to,
                                                 double focal_px, double threshold_px, std::size_t minimum);
[[nodiscard]] std::optional<Rotation> rotation_between(const std::vector<Eigen::Vector2d>& a, const std::vector<Eigen::Vector2d>& b,
                                                       double focal_px, double threshold_px, std::size_t minimum);
// How much worse a rotation-only reconstruction explains consecutive keyframe pairs than free
// homographies do: pooled mean squared one-way transfer error of the solved rotations (through the
// solved lens) over the free homographies' inliers, divided by the homographies' own. About 1 when
// the camera only rotates; well above 1 when it translates in front of a (near-)planar scene.
[[nodiscard]] double rotation_fit_ratio(const Reconstruction&, const SolveData&, const std::vector<std::uint32_t>& keyframes);
// The pre-solve consensus check: per frame pair (stride with enough image motion), robust
// fundamental-matrix and homography fits over the tracks seen on both frames; a track is erratic
// when it is an outlier to both models in more than half of at least two pairs. Manual tracks are
// never flagged.
[[nodiscard]] core::CameraSolveConsensus consensus_check(const SolveData&, const SolveLens&, std::stop_token);
} // namespace vecto::motion_analysis
