#include "vecto/platform/environment.hpp"
#include "camera_bundle.hpp"
#include "vecto/core/lens_model.hpp"
#include "vecto/core/playback_cache.hpp"
#include <ceres/ceres.h>
#include <ceres/manifold.h>
#include <ceres/rotation.h>
#include <ceres/sphere_manifold.h>
#include <Eigen/Cholesky>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <memory>
#include <unordered_map>

namespace vecto::motion_analysis {
namespace {
// Raw-pixel residual of a landmark through the pose and the shared lens equation (lens_model.hpp; focal,
// k1, k2 are parameter blocks, a locked one held constant; the model, k3 and the tangential terms come
// only from a known lens and are constants). Unweighted: a manual track's weight scales its loss, so
// the robust threshold stays in raw pixels (review m8).
struct Reprojection final {
  double u, v, f0, cx, cy;
  core::LensModelKind model{core::LensModelKind::brown_conrady};
  double k3{}, p1{}, p2{};
  template <class T> bool operator()(const T* q, const T* t, const T* point, const T* focal, const T* k1, const T* k2, T* r) const {
    T p[3];
    ceres::UnitQuaternionRotatePoint(q, point, p);
    p[0] += t[0]; p[1] += t[1]; p[2] += t[2];
    if (!(p[2] > T(1e-12))) return false;  // never adjusted behind the camera
    return pixel(p, focal, k1, k2, r);
  }
  template <class T> bool pixel(const T* p, const T* focal, const T* k1, const T* k2, T* r) const {
    const T x = p[0] / p[2], y = p[1] / p[2];
    T dx, dy;
    core::lens_distort_normalised(model, k1[0], k2[0], T(k3), T(p1), T(p2), x, y, dx, dy);
    const T f = focal[0] * T(f0);
    r[0] = f * dx + T(cx) - T(u);
    r[1] = f * dy + T(cy) - T(v);
    return true;
  }
};
// Rotation-only camera: a unit direction rotated into the camera, no translation.
struct DirectionReprojection final {
  Reprojection base;
  template <class T> bool operator()(const T* q, const T* direction, const T* focal, const T* k1, const T* k2, T* r) const {
    T p[3];
    ceres::UnitQuaternionRotatePoint(q, direction, p);
    if (!(p[2] > T(1e-12))) return false;
    return base.pixel(p, focal, k1, k2, r);
  }
};
struct FocalPrior final {
  double log_prior, inverse_sigma, f0;
  template <class T> bool operator()(const T* focal, T* r) const {
    r[0] = (log(focal[0] * T(f0)) - T(log_prior)) * T(inverse_sigma);
    return true;
  }
};
struct ZeroPrior final {
  double inverse_sigma;
  template <class T> bool operator()(const T* value, T* r) const { r[0] = value[0] * T(inverse_sigma); return true; }
};
class StopCallback final : public ceres::IterationCallback {
 public:
  explicit StopCallback(std::stop_token stop) : stop_(std::move(stop)) {}
  ceres::CallbackReturnType operator()(const ceres::IterationSummary&) override {
    return stop_.stop_requested() ? ceres::SOLVER_ABORT : ceres::SOLVER_CONTINUE;
  }
 private:
  std::stop_token stop_;
};
// One adjusted observation: its cost function, parameter blocks and weight (for the covariance pass).
struct Term final {
  ceres::CostFunction* cost{};
  std::uint32_t frame{}, track{};
  double weight{1};
};
struct Intrinsics final { double focal_rel{}, k1{}, k2{}; };
bool finite3(const double* v) noexcept { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }
// Inputs Ceres must never see (its CHECKs abort the process, review m15): non-finite or degenerate
// lens values, intrinsics outside their bounds, non-finite or zero quaternions, non-finite poses.
bool valid_inputs(const Reconstruction& rec, const Intrinsics& in) noexcept {
  const auto& lens = rec.lens;
  if (!std::isfinite(lens.focal) || !(lens.focal > 0) || !std::isfinite(lens.cx) || !std::isfinite(lens.cy)) return false;
  if (!(in.focal_rel >= .02 && in.focal_rel <= 50) || !(in.k1 >= -1 && in.k1 <= 1) || !(in.k2 >= -1 && in.k2 <= 1)) return false;
  for (const auto& pose : rec.poses) {
    if (!pose.registered) continue;
    const double n = pose.q[0] * pose.q[0] + pose.q[1] * pose.q[1] + pose.q[2] * pose.q[2] + pose.q[3] * pose.q[3];
    if (!std::isfinite(n) || n < 1e-12 || !finite3(pose.t.data())) return false;
  }
  return true;
}
// Conditional covariance of the released intrinsics: Schur complement of the landmarks out of the
// Gauss-Newton normal matrix in the tangent spaces, with the loss weights at the solution. Each
// observation touches at most four column segments (its camera, focal, k1, k2), so the accumulation
// stays proportional to the observations. Data information is J'WJ / variance; priors add their own
// information (review m9: not scaled by the residual variance).
std::optional<Eigen::Matrix3d> intrinsics_covariance(const Reconstruction& rec, const std::vector<Term>& terms,
    const std::vector<int>& role, const BundleOptions& options, double f0, Intrinsics& in, double loss) {
  if (!options.focal && !options.k1 && !options.k2) return std::nullopt;
  const ceres::QuaternionManifold quaternion;
  const ceres::SphereManifold<3> sphere;
  // Camera tangent columns: rotation 3, translation 3 (2 on the gauge sphere; none rotation-only).
  std::vector<int> column(rec.poses.size(), -1), translation_size(rec.poses.size(), 0);
  int columns = 0;
  for (std::size_t f = 0; f < rec.poses.size(); ++f) {
    if (role[f] != 1 || f == rec.reference) continue;
    column[f] = columns;
    translation_size[f] = rec.rotation_only ? 0 : f == rec.second ? 2 : 3;
    columns += 3 + translation_size[f];
  }
  const std::array<int, 3> lens_column{options.focal ? columns++ : -1, options.k1 ? columns++ : -1, options.k2 ? columns++ : -1};
  using Block = Eigen::Matrix<double, 2, Eigen::Dynamic>;
  struct Segment final { int column; Block jacobian; };
  Eigen::MatrixXd s = Eigen::MatrixXd::Zero(columns, columns);
  // A landmark's tangent: 3 (a point) or 2 (a rotation-only direction on its sphere).
  const int point_size = rec.rotation_only ? 2 : 3;
  struct PointBlock final {
    Eigen::MatrixXd hpp;
    std::vector<std::pair<int, Eigen::MatrixXd>> cross; // by segment column
  };
  std::unordered_map<std::uint32_t, PointBlock> blocks;
  double squared{}; std::size_t rows{};
  for (const auto& term : terms) {
    const auto& pose = rec.poses[term.frame];
    const double* point = rec.points[term.track].data();
    std::vector<const double*> parameters{pose.q.data()};
    if (!rec.rotation_only) parameters.push_back(pose.t.data());
    parameters.push_back(point); parameters.push_back(&in.focal_rel); parameters.push_back(&in.k1); parameters.push_back(&in.k2);
    double residual[2];
    Eigen::Matrix<double, 2, 4, Eigen::RowMajor> jq; Eigen::Matrix<double, 2, 3, Eigen::RowMajor> jt, jp;
    std::array<Eigen::Matrix<double, 2, 1>, 3> jl;
    std::vector<double*> jacobians{jq.data()};
    if (!rec.rotation_only) jacobians.push_back(jt.data());
    jacobians.push_back(jp.data());
    for (auto& j : jl) jacobians.push_back(j.data());
    if (!term.cost->Evaluate(parameters.data(), residual, jacobians.data())) continue;
    const double norm = std::hypot(residual[0], residual[1]);
    const double weight = term.weight * (options.robust && norm > loss ? loss / norm : 1.);
    squared += weight * norm * norm; rows += 2;
    std::vector<Segment> segments;
    if (column[term.frame] >= 0) {
      // Tangent Jacobians: d residual / d delta = J_ambient * PlusJacobian.
      Block jc(2, 3 + translation_size[term.frame]);
      Eigen::Matrix<double, 4, 3, Eigen::RowMajor> plus_q;
      quaternion.PlusJacobian(pose.q.data(), plus_q.data());
      jc.leftCols<3>() = jq * plus_q;
      if (translation_size[term.frame] == 3) jc.rightCols<3>() = jt;
      else if (translation_size[term.frame] == 2) {
        Eigen::Matrix<double, 3, 2, Eigen::RowMajor> plus_t;
        sphere.PlusJacobian(pose.t.data(), plus_t.data());
        jc.rightCols<2>() = jt * plus_t;
      }
      segments.push_back({column[term.frame], jc});
    }
    for (std::size_t k = 0; k < 3; ++k) if (lens_column[k] >= 0) segments.push_back({lens_column[k], Block(jl[k])});
    for (const auto& a : segments)
      for (const auto& b : segments)
        s.block(a.column, b.column, a.jacobian.cols(), b.jacobian.cols()).noalias() += weight * a.jacobian.transpose() * b.jacobian;
    if (options.points) {
      Block jpt(2, point_size);
      if (rec.rotation_only) {
        Eigen::Matrix<double, 3, 2, Eigen::RowMajor> plus_d;
        sphere.PlusJacobian(point, plus_d.data());
        jpt = jp * plus_d;
      } else jpt = jp;
      auto& block = blocks[term.track];
      if (block.hpp.size() == 0) block.hpp = Eigen::MatrixXd::Zero(point_size, point_size);
      block.hpp.noalias() += weight * jpt.transpose() * jpt;
      for (const auto& a : segments) {
        const Eigen::MatrixXd cross = weight * jpt.transpose() * a.jacobian;
        const auto at = std::ranges::find(block.cross, a.column, &std::pair<int, Eigen::MatrixXd>::first);
        if (at == block.cross.end()) block.cross.emplace_back(a.column, cross);
        else at->second += cross;
      }
    }
  }
  const std::size_t parameters = std::size_t(columns) + (options.points ? std::size_t(point_size) * blocks.size() : 0);
  if (rows <= parameters) return std::nullopt;
  const double variance = std::max(1e-12, squared / double(rows - parameters));
  // Priors as information in the variance-scaled system: (J'WJ / v + P) = (J'WJ + v P) / v.
  if (lens_column[0] >= 0 && options.focal_prior) {
    const double d = 1. / (in.focal_rel * options.focal_prior_sigma);
    s(lens_column[0], lens_column[0]) += variance * d * d;
  }
  if (lens_column[1] >= 0) { const double d = 1. / options.k1_prior_sigma; s(lens_column[1], lens_column[1]) += variance * d * d; }
  if (lens_column[2] >= 0) { const double d = 1. / options.k2_prior_sigma; s(lens_column[2], lens_column[2]) += variance * d * d; }
  for (const auto& [track, block] : blocks) {
    const Eigen::LDLT<Eigen::MatrixXd> inverse(block.hpp);
    if (inverse.info() != Eigen::Success || !inverse.isPositive()) continue;
    for (const auto& [ca, a] : block.cross) {
      const Eigen::MatrixXd solved = inverse.solve(a);
      for (const auto& [cb, b] : block.cross)
        s.block(cb, ca, b.cols(), a.cols()).noalias() -= b.transpose() * solved;
    }
  }
  const Eigen::LDLT<Eigen::MatrixXd> factor(s);
  if (factor.info() != Eigen::Success || !factor.isPositive()) return std::nullopt;
  Eigen::MatrixXd unit = Eigen::MatrixXd::Zero(columns, 3);
  for (int k = 0; k < 3; ++k) if (lens_column[std::size_t(k)] >= 0) unit(lens_column[std::size_t(k)], k) = 1;
  const Eigen::MatrixXd solved = factor.solve(unit);
  const std::array<double, 3> scale{f0, 1, 1}; // focal back to px
  Eigen::Matrix3d result = Eigen::Matrix3d::Zero();
  for (int a = 0; a < 3; ++a)
    for (int b = 0; b < 3; ++b)
      if (lens_column[std::size_t(a)] >= 0 && lens_column[std::size_t(b)] >= 0)
        result(a, b) = solved(lens_column[std::size_t(a)], b) * scale[std::size_t(a)] * scale[std::size_t(b)] * variance;
  if (!result.allFinite() || result(0, 0) < 0 || result(1, 1) < 0 || result(2, 2) < 0) return std::nullopt;
  return result;
}
// The robust loss of one observation weight (manual tracks weigh kCameraSolveManualWeight).
class Losses final {
 public:
  Losses(bool robust, double scale) : huber_(scale), robust_(robust) {}
  ceres::LossFunction* of(double weight) {
    if (weight == 1) return robust_ ? &huber_ : nullptr;
    for (auto& [w, loss] : scaled_) if (w == weight) return loss.get();
    scaled_.emplace_back(weight, std::make_unique<ceres::ScaledLoss>(robust_ ? &huber_ : nullptr, weight, ceres::DO_NOT_TAKE_OWNERSHIP));
    return scaled_.back().second.get();
  }
 private:
  ceres::HuberLoss huber_;
  bool robust_;
  std::vector<std::pair<double, std::unique_ptr<ceres::LossFunction>>> scaled_;
};
} // namespace

BundleReport bundle_adjust(Reconstruction& rec, const SolveData& data, const BundleOptions& options, std::stop_token stop) {
  BundleReport report;
  const double f0 = data.diagonal();
  Intrinsics in{rec.lens.focal / f0, rec.lens.k1, rec.lens.k2};
  if (!(f0 > 0) || !valid_inputs(rec, in)) return report;
  std::vector<int> role(rec.poses.size(), 0);
  for (const auto f : options.fixed_frames) if (f < role.size() && rec.poses[f].registered) role[f] = 2;
  for (const auto f : options.frames) if (f < role.size() && rec.poses[f].registered) role[f] = 1;
  // Landmarks constrained by an optimised camera (a local adjustment leaves the others alone).
  std::vector<bool> active(rec.points.size(), false);
  for (std::uint32_t o = 0; o < data.observations.size(); ++o) {
    const auto& ob = data.observations[o];
    if (rec.inlier[o] && rec.point_valid[ob.track] && role[ob.frame] == 1 && finite3(rec.points[ob.track].data())) active[ob.track] = true;
  }
  ceres::Problem::Options problem_options;
  problem_options.loss_function_ownership = ceres::DO_NOT_TAKE_OWNERSHIP;
  problem_options.manifold_ownership = ceres::DO_NOT_TAKE_OWNERSHIP;
  ceres::Problem problem(problem_options);
  Losses losses(options.robust, options.loss_scale);
  ceres::QuaternionManifold quaternion;
  ceres::SphereManifold<3> sphere;
  std::vector<Term> terms;
  std::vector<bool> used_frame(rec.poses.size(), false), used_point(rec.points.size(), false);
  for (std::uint32_t o = 0; o < data.observations.size(); ++o) {
    const auto& ob = data.observations[o];
    if (!rec.inlier[o] || !active[ob.track] || role[ob.frame] == 0) continue;
    auto& pose = rec.poses[ob.frame];
    double* point = rec.points[ob.track].data();
    // A point behind a camera at the start cannot be adjusted through it.
    if (!project(rec, ob.frame, rec.points[ob.track])) continue;
    const Reprojection base{ob.raw.x(), ob.raw.y(), f0, rec.lens.cx, rec.lens.cy, rec.lens.model, rec.lens.k3, rec.lens.p1, rec.lens.p2};
    ceres::CostFunction* cost{};
    auto* loss = losses.of(ob.weight);
    if (rec.rotation_only) {
      cost = new ceres::AutoDiffCostFunction<DirectionReprojection, 2, 4, 3, 1, 1, 1>(new DirectionReprojection{base});
      problem.AddResidualBlock(cost, loss, pose.q.data(), point, &in.focal_rel, &in.k1, &in.k2);
    } else {
      cost = new ceres::AutoDiffCostFunction<Reprojection, 2, 4, 3, 3, 1, 1, 1>(new Reprojection{base});
      problem.AddResidualBlock(cost, loss, pose.q.data(), pose.t.data(), point, &in.focal_rel, &in.k1, &in.k2);
    }
    terms.push_back({cost, ob.frame, ob.track, ob.weight});
    used_frame[ob.frame] = true; used_point[ob.track] = true;
  }
  if (terms.empty()) return report;
  for (std::uint32_t f = 0; f < rec.poses.size(); ++f) {
    if (!used_frame[f]) continue;
    auto& pose = rec.poses[f];
    problem.SetManifold(pose.q.data(), &quaternion);
    const bool fixed = role[f] == 2 || f == rec.reference;
    if (!rec.rotation_only && f == rec.second && !fixed) problem.SetManifold(pose.t.data(), &sphere);
    if (fixed) {
      problem.SetParameterBlockConstant(pose.q.data());
      if (!rec.rotation_only) problem.SetParameterBlockConstant(pose.t.data());
    }
  }
  for (std::uint32_t p = 0; p < rec.points.size(); ++p) {
    if (!used_point[p]) continue;
    if (rec.rotation_only) problem.SetManifold(rec.points[p].data(), &sphere);
    if (!options.points) problem.SetParameterBlockConstant(rec.points[p].data());
  }
  if (!options.focal) problem.SetParameterBlockConstant(&in.focal_rel);
  else {
    problem.SetParameterLowerBound(&in.focal_rel, 0, .02);
    problem.SetParameterUpperBound(&in.focal_rel, 0, 50);
    if (options.focal_prior && *options.focal_prior > 0 && std::isfinite(*options.focal_prior))
      problem.AddResidualBlock(new ceres::AutoDiffCostFunction<FocalPrior, 1, 1>(
          new FocalPrior{std::log(*options.focal_prior), 1. / options.focal_prior_sigma, f0}), nullptr, &in.focal_rel);
  }
  for (const auto& [released, value, sigma] : {std::tuple{options.k1, &in.k1, options.k1_prior_sigma}, std::tuple{options.k2, &in.k2, options.k2_prior_sigma}}) {
    if (!released) { problem.SetParameterBlockConstant(value); continue; }
    problem.SetParameterLowerBound(value, 0, -1);
    problem.SetParameterUpperBound(value, 0, 1);
    problem.AddResidualBlock(new ceres::AutoDiffCostFunction<ZeroPrior, 1, 1>(new ZeroPrior{1. / sigma}), nullptr, value);
  }
  std::size_t optimised = 0;
  for (std::uint32_t f = 0; f < rec.poses.size(); ++f) optimised += used_frame[f] && role[f] == 1;
  // Extra Ceres threads come from the shared CPU budget for this adjustment's lifetime (review M4).
  core::PlaybackCpuLease lease;
  unsigned threads = 1;
  if (options.threads > 1) {
    lease = core::PlaybackCache::instance().reserve_cpus(options.threads - 1);
    threads = lease.count + 1;
  }
  ceres::Solver::Options solver;
  solver.num_threads = int(threads);
  solver.max_num_iterations = options.iterations;
  solver.logging_type = ceres::SILENT;
  solver.minimizer_progress_to_stdout = false;
  solver.function_tolerance = 1e-7;
  solver.gradient_tolerance = 1e-10;
  solver.parameter_tolerance = 1e-9;
  // The shared intrinsics and long-lived tracks make the reduced camera system nearly dense: a dense
  // Schur complement factorises it fastest up to several hundred cameras; beyond, the sparse one.
  if (!options.points) solver.linear_solver_type = ceres::DENSE_QR;
  else if (optimised <= 800) solver.linear_solver_type = ceres::DENSE_SCHUR;
  else {
    solver.linear_solver_type = ceres::SPARSE_SCHUR;
    solver.sparse_linear_algebra_library_type = ceres::EIGEN_SPARSE;
  }
  StopCallback callback(stop);
  solver.callbacks.push_back(&callback);
  ceres::Solver::Summary summary;
  ceres::Solve(solver, &problem, &summary);
  lease = {};
  report.threads = threads;
  if (vecto::platform::environment_set("VECTO_CAMERA_SOLVE_TRACE") && terms.size() > 20000)
    std::fprintf(stderr, "  bundle: %zu residuals, %u threads, %d iterations (%d ok), total %.2f s: linear %.2f, jacobian %.2f, residual %.2f, preprocess %.2f, %s\n",
                 terms.size(), threads, int(summary.iterations.size()), summary.num_successful_steps, summary.total_time_in_seconds,
                 summary.linear_solver_time_in_seconds, summary.jacobian_evaluation_time_in_seconds, summary.residual_evaluation_time_in_seconds,
                 summary.preprocessor_time_in_seconds, ceres::LinearSolverTypeToString(solver.linear_solver_type));
  if (stop.stop_requested()) return report;
  report.usable = summary.IsSolutionUsable() && std::isfinite(in.focal_rel) && std::isfinite(in.k1) && std::isfinite(in.k2);
  report.iterations = int(summary.iterations.size());
  report.initial_cost = summary.initial_cost; report.final_cost = summary.final_cost;
  report.residuals = terms.size(); report.parameters = std::size_t(summary.num_effective_parameters);
  rec.iterations += report.iterations;
  if (report.usable) {
    rec.lens.focal = in.focal_rel * f0; rec.lens.k1 = in.k1; rec.lens.k2 = in.k2;
    for (auto& pose : rec.poses) {
      const double n = std::sqrt(pose.q[0] * pose.q[0] + pose.q[1] * pose.q[1] + pose.q[2] * pose.q[2] + pose.q[3] * pose.q[3]);
      if (n > 0) for (auto& c : pose.q) c /= n;
    }
  }
  double sum{}; std::size_t count{};
  for (const auto& term : terms) {
    const auto o = data.find(term.track, term.frame);
    if (!o) continue;
    const double e = reprojection_error(rec, data, *o);
    if (std::isfinite(e)) { sum += e * e; ++count; }
  }
  report.rms = count ? std::sqrt(sum / double(count)) : 0;
  if (options.covariance && report.usable)
    report.covariance = intrinsics_covariance(rec, terms, role, options, f0, in, options.loss_scale);
  return report;
}

std::size_t refine_pose(const Reconstruction& rec, const SolveData& data, std::uint32_t frame, SolvePose& pose, double inlier_px,
                        const std::vector<std::uint32_t>* fit) {
  // A solo pose against fixed landmarks and intrinsics; touches nothing shared (frames register in parallel).
  const double f0 = data.diagonal();
  Intrinsics in{rec.lens.focal / f0, rec.lens.k1, rec.lens.k2};
  {
    const double n = pose.q[0] * pose.q[0] + pose.q[1] * pose.q[1] + pose.q[2] * pose.q[2] + pose.q[3] * pose.q[3];
    if (!(f0 > 0) || !valid_inputs(rec, in) || !std::isfinite(n) || n < 1e-12 || !finite3(pose.t.data())) return 0;
  }
  ceres::Problem::Options problem_options;
  problem_options.loss_function_ownership = ceres::DO_NOT_TAKE_OWNERSHIP;
  problem_options.manifold_ownership = ceres::DO_NOT_TAKE_OWNERSHIP;
  ceres::Problem problem(problem_options);
  Losses losses(true, 1.5);
  ceres::QuaternionManifold quaternion;
  std::vector<std::array<double, 3>> points;
  const auto& fitted = fit ? *fit : data.by_frame[frame];
  points.reserve(fitted.size());
  const auto in_front = [&](const Eigen::Vector3d& x) {
    const Eigen::Vector3d c = rec.rotation_only ? Eigen::Vector3d(pose.rotation() * x) : pose.apply(x);
    return c.z() > 1e-12;
  };
  for (const auto o : fitted) {
    const auto& ob = data.observations[o];
    if (!rec.point_valid[ob.track] || !finite3(rec.points[ob.track].data()) || !in_front(rec.points[ob.track])) continue;
    const auto& x = rec.points[ob.track];
    points.push_back({x.x(), x.y(), x.z()});
    const Reprojection base{ob.raw.x(), ob.raw.y(), f0, rec.lens.cx, rec.lens.cy, rec.lens.model, rec.lens.k3, rec.lens.p1, rec.lens.p2};
    if (rec.rotation_only)
      problem.AddResidualBlock(new ceres::AutoDiffCostFunction<DirectionReprojection, 2, 4, 3, 1, 1, 1>(new DirectionReprojection{base}),
                               losses.of(ob.weight), pose.q.data(), points.back().data(), &in.focal_rel, &in.k1, &in.k2);
    else
      problem.AddResidualBlock(new ceres::AutoDiffCostFunction<Reprojection, 2, 4, 3, 3, 1, 1, 1>(new Reprojection{base}),
                               losses.of(ob.weight), pose.q.data(), pose.t.data(), points.back().data(), &in.focal_rel, &in.k1, &in.k2);
    problem.SetParameterBlockConstant(points.back().data());
  }
  if (points.size() < 4) return 0;
  problem.SetManifold(pose.q.data(), &quaternion);
  problem.SetParameterBlockConstant(&in.focal_rel);
  problem.SetParameterBlockConstant(&in.k1);
  problem.SetParameterBlockConstant(&in.k2);
  ceres::Solver::Options solver;
  solver.num_threads = 1; solver.max_num_iterations = 25; solver.logging_type = ceres::SILENT;
  solver.linear_solver_type = ceres::DENSE_QR;
  ceres::Solver::Summary summary;
  ceres::Solve(solver, &problem, &summary);
  if (!summary.IsSolutionUsable()) return 0;
  const double n = std::sqrt(pose.q[0] * pose.q[0] + pose.q[1] * pose.q[1] + pose.q[2] * pose.q[2] + pose.q[3] * pose.q[3]);
  if (!(n > 0) || !std::isfinite(n)) return 0;
  for (auto& c : pose.q) c /= n;
  std::size_t inliers{};
  for (const auto o : data.by_frame[frame]) {
    const auto& ob = data.observations[o];
    if (!rec.point_valid[ob.track]) continue;
    const Eigen::Vector3d c = rec.rotation_only ? Eigen::Vector3d(pose.rotation() * rec.points[ob.track]) : pose.apply(rec.points[ob.track]);
    if (!(c.z() > 1e-12)) continue;
    if ((rec.lens.pixel(c.head<2>() / c.z()) - ob.raw).norm() <= inlier_px) ++inliers;
  }
  return inliers;
}
} // namespace vecto::motion_analysis
