#pragma once
// Private state of the camera solver (TRACK-003; motion-tracking.md 11.3-11.5). Eigen stays inside the
// analysis adapter; OpenCV lives in camera_solve_geometry.cpp, Ceres in camera_bundle.cpp.
#include "vecto/core/camera_solver.hpp"
#include "vecto/core/lens_model.hpp"
#include <Eigen/Core>
#include <Eigen/Geometry>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <stop_token>
#include <vector>

namespace vecto::motion_analysis {
// The shared lens (lens_model.hpp, tracking_lens.hpp): raw = c + f d(x), x ideal normalised. The solve
// estimates focal, k1 and k2 (under the observability gates of camera_solve_lens.hpp); the model, k3 and
// the tangential terms come only from a supplied (known) lens and stay locked.
struct SolveLens final {
  double focal{1000}, cx{}, cy{}, k1{}, k2{};
  core::LensModelKind model{core::LensModelKind::brown_conrady};
  double k3{}, p1{}, p2{};
  [[nodiscard]] static SolveLens of(const core::TrackingLens& l) noexcept {
    return {l.focal, l.center.x, l.center.y, l.k1, l.k2, l.model, l.k3, l.p1, l.p2};
  }
  [[nodiscard]] core::TrackingLens tracking() const noexcept {
    core::TrackingLens l;
    l.known = true; l.focal = focal; l.center = {cx, cy}; l.k1 = k1; l.k2 = k2; l.model = model; l.k3 = k3; l.p1 = p1; l.p2 = p2;
    return l;
  }
  [[nodiscard]] core::LensTerms terms() const noexcept { return {k1, k2, k3, p1, p2}; }
  [[nodiscard]] Eigen::Vector2d distort(const Eigen::Vector2d& x) const noexcept {
    const auto d = core::lens_distort(model, terms(), x.x(), x.y());
    return {d[0], d[1]};
  }
  [[nodiscard]] Eigen::Vector2d pixel(const Eigen::Vector2d& x) const noexcept {
    return Eigen::Vector2d(cx, cy) + focal * distort(x);
  }
  // Ideal normalised coordinates of a raw pixel (the shared inverse; outside the lens's invertible
  // domain the raw normalised point itself).
  [[nodiscard]] Eigen::Vector2d normalise(const Eigen::Vector2d& raw) const noexcept {
    const Eigen::Vector2d d = (raw - Eigen::Vector2d(cx, cy)) / focal;
    if (core::lens_identity(model, terms())) return d;
    const auto x = core::lens_undistort(model, terms(), d.x(), d.y());
    return x ? Eigen::Vector2d((*x)[0], (*x)[1]) : d;
  }
};
// World -> camera: c = R X + t, rotation as a unit quaternion (w, x, y, z), Ceres' order.
struct SolvePose final {
  std::array<double, 4> q{1, 0, 0, 0};
  std::array<double, 3> t{};
  bool registered{};
  [[nodiscard]] Eigen::Matrix3d rotation() const noexcept {
    return Eigen::Quaterniond(q[0], q[1], q[2], q[3]).normalized().toRotationMatrix();
  }
  [[nodiscard]] Eigen::Vector3d translation() const noexcept { return {t[0], t[1], t[2]}; }
  [[nodiscard]] Eigen::Vector3d center() const noexcept { return -rotation().transpose() * translation(); }
  void set(const Eigen::Matrix3d& r, const Eigen::Vector3d& translation) noexcept {
    Eigen::Quaterniond e(r); e.normalize();
    q = {e.w(), e.x(), e.y(), e.z()}; t = {translation.x(), translation.y(), translation.z()};
  }
  [[nodiscard]] Eigen::Vector3d apply(const Eigen::Vector3d& world) const noexcept { return rotation() * world + translation(); }
};
struct SolveObservation final {
  std::uint32_t track{}, frame{};
  Eigen::Vector2d raw;
  double weight{1};
};
// The problem's observations grouped both ways (indices into `observations`).
struct SolveData final {
  std::uint32_t width{}, height{}, frames{};
  std::vector<SolveObservation> observations; // by track, then frame
  std::vector<std::vector<std::uint32_t>> by_track, by_frame;
  std::vector<bool> manual;
  [[nodiscard]] double diagonal() const noexcept { return std::hypot(double(width), double(height)); }
  // The observation of `track` on `frame`, if any (binary search over the track's frames).
  [[nodiscard]] std::optional<std::uint32_t> find(std::uint32_t track, std::uint32_t frame) const noexcept;
};
[[nodiscard]] SolveData solve_data(const core::CameraSolveProblem&, const std::vector<bool>* excluded = nullptr);
// The reconstruction being built: a pose per frame, a point (or direction) per track, inlier flags
// per observation, the intrinsics and the gauge (reference camera fixed, `second`'s translation
// keeps its norm).
struct Reconstruction final {
  SolveLens lens;
  std::vector<SolvePose> poses;
  std::vector<Eigen::Vector3d> points;
  std::vector<bool> point_valid;
  std::vector<bool> inlier;
  std::uint32_t reference{}, second{};
  bool rotation_only{};
  int iterations{};
};
// Reprojection of a point (or, rotation-only, a direction) into raw pixels; none behind the camera.
[[nodiscard]] std::optional<Eigen::Vector2d> project(const Reconstruction&, std::uint32_t frame, const Eigen::Vector3d& point) noexcept;
[[nodiscard]] double reprojection_error(const Reconstruction&, const SolveData&, std::uint32_t observation) noexcept;
// Largest angle (degrees) between the viewing rays of a landmark from its registered observations.
[[nodiscard]] double triangulation_angle(const Reconstruction&, const SolveData&, std::uint32_t track) noexcept;
inline constexpr double kDegrees = 57.29577951308232;
} // namespace vecto::motion_analysis
