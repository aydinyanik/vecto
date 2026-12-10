#include "lens_calibration_fit.hpp"
#include "vecto/core/lens_model.hpp"
#include <ceres/ceres.h>
#include <ceres/rotation.h>
#include <Eigen/Cholesky>
#include <Eigen/Core>
#include <opencv2/calib3d.hpp>
#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>

namespace vecto::motion_analysis {
namespace {
// Raw-pixel residual of one target point through its frame's pose and the shared lens equation.
struct TargetResidual final {
  double X, Y, u, v, f0, c0x, c0y;
  core::LensModelKind model;
  template <class T>
  bool operator()(const T* pose, const T* focal, const T* cx, const T* cy, const T* k1, const T* k2, const T* k3, const T* p1, const T* p2,
                  T* r) const {
    const T point[3] = {T(X), T(Y), T(0)};
    T p[3];
    ceres::AngleAxisRotatePoint(pose, point, p);
    p[0] += pose[3]; p[1] += pose[4]; p[2] += pose[5];
    if (!(p[2] > T(1e-9))) return false; // never adjusted behind the camera
    const T x = p[0] / p[2], y = p[1] / p[2];
    T du, dv;
    core::lens_distort_normalised(model, k1[0], k2[0], k3[0], p1[0], p2[0], x, y, du, dv);
    const T f = focal[0] * T(f0);
    r[0] = T(c0x) + cx[0] * T(f0) + f * du - T(u);
    r[1] = T(c0y) + cy[0] * T(f0) + f * dv - T(v);
    return true;
  }
};
using TargetCost = ceres::AutoDiffCostFunction<TargetResidual, 2, 6, 1, 1, 1, 1, 1, 1, 1, 1>;
struct ZeroPrior final {
  double inverse_sigma;
  template <class T> bool operator()(const T* value, T* r) const { r[0] = value[0] * T(inverse_sigma); return true; }
};
// Prior sigmas (in parameter units); none for focal and k1, which the data always has to determine.
constexpr std::array<double, intrinsic_count> kPriorSigma{0, .1, .1, 0, .5, .5, .05, .05};
class StopCallback final : public ceres::IterationCallback {
 public:
  explicit StopCallback(std::stop_token stop) : stop_(std::move(stop)) {}
  ceres::CallbackReturnType operator()(const ceres::IterationSummary&) override {
    return stop_.stop_requested() ? ceres::SOLVER_ABORT : ceres::SOLVER_CONTINUE;
  }
 private:
  std::stop_token stop_;
};
bool finite_fit(const CalibrationFit& fit) noexcept {
  for (const double v : fit.in) if (!std::isfinite(v)) return false;
  if (!(fit.in[focal_rel] > .01 && fit.in[focal_rel] < 50) || !(fit.f0 > 0)) return false;
  for (const auto& frame : fit.frames)
    if (frame.active) for (const double v : frame.pose) if (!std::isfinite(v)) return false;
  return true;
}
TargetResidual residual_of(const CalibrationFit& fit, core::Point layout, core::Point observed) {
  return {layout.x, layout.y, observed.x, observed.y, fit.f0, fit.c0x, fit.c0y, fit.model};
}
// Bounds of each intrinsic (parameter units).
std::array<double, 2> bounds(const CalibrationFit& fit, std::size_t i) noexcept {
  switch (i) {
    case focal_rel: return {.02, 20};
    case cx_rel: return {-fit.c0x / fit.f0, fit.c0x / fit.f0};
    case cy_rel: return {-fit.c0y / fit.f0, fit.c0y / fit.f0};
    case p1: case p2: return {-core::kLensTangentialLimit, core::kLensTangentialLimit};
    default: return {-core::kLensRadialLimit, core::kLensRadialLimit};
  }
}
} // namespace

core::TrackingLens CalibrationFit::lens() const noexcept {
  core::TrackingLens lens;
  lens.known = true;
  lens.model = model;
  lens.focal = f0 * in[focal_rel];
  lens.center = {c0x + f0 * in[cx_rel], c0y + f0 * in[cy_rel]};
  lens.set_terms({in[k1], in[k2], in[k3], in[p1], in[p2]});
  return lens;
}

void pose_calibration_frames(CalibrationFit& fit, const std::vector<core::Point>& layout) {
  const auto lens = fit.lens();
  const auto terms = lens.terms();
  const double limit = core::lens_ideal_limit(lens.model, terms);
  for (auto& frame : fit.frames) {
    frame.active = false;
    if (!frame.detection || frame.detection->points.size() != layout.size()) continue;
    std::vector<cv::Point3d> object;
    std::vector<cv::Point2d> image;
    for (std::size_t k = 0; k < layout.size(); ++k) {
      const auto& p = frame.detection->points[k];
      const auto ideal = core::lens_undistort(lens.model, terms, (p.x - lens.center.x) / lens.focal, (p.y - lens.center.y) / lens.focal, limit);
      if (!ideal) continue;
      object.emplace_back(layout[k].x, layout[k].y, 0);
      image.emplace_back((*ideal)[0], (*ideal)[1]);
    }
    if (object.size() < 6) continue;
    cv::Mat rvec, tvec;
    try {
      if (!cv::solvePnP(object, image, cv::Mat::eye(3, 3, CV_64F), cv::noArray(), rvec, tvec, false, cv::SOLVEPNP_IPPE)) continue;
    } catch (const cv::Exception&) { continue; }
    std::array<double, 6> pose{rvec.at<double>(0), rvec.at<double>(1), rvec.at<double>(2), tvec.at<double>(0), tvec.at<double>(1),
                               tvec.at<double>(2)};
    if (!(pose[5] > 0) || !std::ranges::all_of(pose, [](double v) { return std::isfinite(v); })) continue;
    frame.pose = pose;
    frame.active = true;
  }
}

CalibrationFitReport adjust_calibration(CalibrationFit& fit, const std::vector<core::Point>& layout, std::stop_token stop, int iterations,
                                        bool poses_only) {
  CalibrationFitReport report;
  if (!finite_fit(fit)) return report;
  ceres::Problem problem;
  auto& in = fit.in;
  for (auto& frame : fit.frames) {
    // A frame whose points do not all project (behind the camera) under its start is left out.
    if (frame.active && calibration_errors(fit, frame, layout).size() != layout.size()) frame.active = false;
    if (!frame.active) continue;
    for (std::size_t k = 0; k < layout.size(); ++k) {
      if (!frame.used(k)) continue;
      problem.AddResidualBlock(new TargetCost(new TargetResidual(residual_of(fit, layout[k], frame.detection->points[k]))),
                               new ceres::HuberLoss(kCalibrationLoss), frame.pose.data(), &in[focal_rel], &in[cx_rel], &in[cy_rel],
                               &in[k1], &in[k2], &in[k3], &in[p1], &in[p2]);
      ++report.observations;
    }
  }
  if (report.observations < 12) return report;
  for (std::size_t i = 0; i < intrinsic_count; ++i) {
    if (poses_only || !fit.released[i]) { problem.SetParameterBlockConstant(&in[i]); continue; }
    const auto [low, high] = bounds(fit, i);
    in[i] = std::clamp(in[i], low, high);
    problem.SetParameterLowerBound(&in[i], 0, low);
    problem.SetParameterUpperBound(&in[i], 0, high);
    // The data residuals are raw px (noise about kCalibrationNoiseFloorPx): the prior is weighted on
    // that scale, so it is the stated sigma in a posterior sense (calibration_covariance).
    if (kPriorSigma[i] > 0)
      problem.AddResidualBlock(new ceres::AutoDiffCostFunction<ZeroPrior, 1, 1>(new ZeroPrior{core::kCalibrationNoiseFloorPx / kPriorSigma[i]}),
                               nullptr, &in[i]);
  }
  ceres::Solver::Options options;
  if (poses_only) options.linear_solver_type = ceres::DENSE_QR;
  else {
    // Poses first (eliminated: no residual sees two of them), then the intrinsics.
    options.linear_solver_type = ceres::DENSE_SCHUR;
    auto ordering = std::make_shared<ceres::ParameterBlockOrdering>();
    for (auto& frame : fit.frames) if (frame.active) ordering->AddElementToGroup(frame.pose.data(), 0);
    for (auto& value : in) ordering->AddElementToGroup(&value, 1);
    options.linear_solver_ordering = std::move(ordering);
  }
  options.max_num_iterations = iterations;
  options.num_threads = 1;
  options.logging_type = ceres::SILENT;
  options.minimizer_progress_to_stdout = false;
  options.function_tolerance = 1e-12;
  options.gradient_tolerance = 1e-12;
  options.parameter_tolerance = 1e-12;
  StopCallback callback(stop);
  options.callbacks.push_back(&callback);
  ceres::Solver::Summary summary;
  ceres::Solve(options, &problem, &summary);
  if (stop.stop_requested()) throw std::runtime_error("stopped");
  report.iterations = int(summary.iterations.size());
  report.cost = summary.final_cost;
  report.usable = summary.IsSolutionUsable() && finite_fit(fit);
  if (!report.usable) return report;
  double squared = 0;
  std::size_t count = 0;
  for (const auto& frame : fit.frames) {
    if (!frame.active) continue;
    const auto errors = calibration_errors(fit, frame, layout);
    for (std::size_t k = 0; k < errors.size(); ++k)
      if (frame.used(k)) { squared += errors[k].x * errors[k].x + errors[k].y * errors[k].y; ++count; }
  }
  report.rms = count ? std::sqrt(squared / double(count)) : 0;
  report.usable = count == report.observations && std::isfinite(report.rms);
  return report;
}

std::vector<core::Point> calibration_errors(const CalibrationFit& fit, const CalibrationFit::Frame& frame, const std::vector<core::Point>& layout) {
  std::vector<core::Point> errors;
  if (!frame.detection || frame.detection->points.size() != layout.size()) return errors;
  const auto& in = fit.in;
  for (std::size_t k = 0; k < layout.size(); ++k) {
    double r[2];
    if (!residual_of(fit, layout[k], frame.detection->points[k])(frame.pose.data(), &in[focal_rel], &in[cx_rel], &in[cy_rel], &in[k1], &in[k2],
                                                                &in[k3], &in[p1], &in[p2], r))
      return {};
    // The residual is reprojected - detected; report detected - reprojected.
    errors.push_back({-r[0], -r[1]});
  }
  return errors;
}

std::optional<std::array<std::array<double, intrinsic_count>, intrinsic_count>>
calibration_covariance(const CalibrationFit& fit, const std::vector<core::Point>& layout) {
  std::vector<std::size_t> free;
  for (std::size_t i = 0; i < intrinsic_count; ++i) if (fit.released[i]) free.push_back(i);
  const auto m = Eigen::Index(free.size());
  if (!m) return std::nullopt;
  Eigen::MatrixXd s = Eigen::MatrixXd::Zero(m, m);
  double squared = 0;
  std::size_t rows = 0, poses = 0;
  const auto& in = fit.in;
  for (const auto& frame : fit.frames) {
    if (!frame.active) continue;
    Eigen::Matrix<double, 6, 6> hpp = Eigen::Matrix<double, 6, 6>::Zero();
    Eigen::MatrixXd hpi = Eigen::MatrixXd::Zero(6, m), hii = Eigen::MatrixXd::Zero(m, m);
    for (std::size_t k = 0; k < layout.size(); ++k) {
      if (!frame.used(k)) continue;
      const TargetCost cost(new TargetResidual(residual_of(fit, layout[k], frame.detection->points[k])));
      const double* parameters[9] = {frame.pose.data(), &in[focal_rel], &in[cx_rel], &in[cy_rel], &in[k1], &in[k2], &in[k3], &in[p1], &in[p2]};
      double residual[2];
      Eigen::Matrix<double, 2, 6, Eigen::RowMajor> jp;
      std::array<Eigen::Matrix<double, 2, 1>, intrinsic_count> ji;
      double* jacobians[9] = {jp.data()};
      for (std::size_t i = 0; i < intrinsic_count; ++i) jacobians[i + 1] = ji[i].data();
      if (!cost.Evaluate(parameters, residual, jacobians)) return std::nullopt;
      const double norm = std::hypot(residual[0], residual[1]);
      const double weight = norm > kCalibrationLoss ? kCalibrationLoss / norm : 1.;
      if (norm <= 3 * kCalibrationLoss) { squared += norm * norm; rows += 2; }
      Eigen::MatrixXd j(2, m);
      for (Eigen::Index c = 0; c < m; ++c) j.col(c) = ji[free[std::size_t(c)]];
      hpp.noalias() += weight * jp.transpose() * jp;
      hpi.noalias() += weight * jp.transpose() * j;
      hii.noalias() += weight * j.transpose() * j;
    }
    const Eigen::LDLT<Eigen::Matrix<double, 6, 6>> pose_solve(hpp);
    if (pose_solve.info() != Eigen::Success || !pose_solve.isPositive()) return std::nullopt;
    s.noalias() += hii - hpi.transpose() * pose_solve.solve(hpi);
    ++poses;
  }
  const double dof = double(rows) - 6. * double(poses) - double(m);
  if (!(dof > 0)) return std::nullopt;
  const double variance = std::max(squared / dof, core::kCalibrationNoiseFloorPx * core::kCalibrationNoiseFloorPx);
  Eigen::MatrixXd information = s / variance;
  for (Eigen::Index c = 0; c < m; ++c) {
    const double sigma = kPriorSigma[free[std::size_t(c)]];
    if (sigma > 0) information(c, c) += 1 / (sigma * sigma);
  }
  const Eigen::LDLT<Eigen::MatrixXd> solve(information);
  if (solve.info() != Eigen::Success || !solve.isPositive()) return std::nullopt;
  const Eigen::MatrixXd covariance = solve.solve(Eigen::MatrixXd::Identity(m, m));
  std::array<std::array<double, intrinsic_count>, intrinsic_count> result{};
  for (Eigen::Index a = 0; a < m; ++a)
    for (Eigen::Index b = 0; b < m; ++b) result[free[std::size_t(a)]][free[std::size_t(b)]] = covariance(a, b);
  for (std::size_t i = 0; i < intrinsic_count; ++i) if (!(result[i][i] >= 0) || !std::isfinite(result[i][i])) return std::nullopt;
  return result;
}
} // namespace vecto::motion_analysis
