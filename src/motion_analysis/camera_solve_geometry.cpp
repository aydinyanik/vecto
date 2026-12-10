#include "camera_solve_geometry.hpp"
#include <opencv2/calib3d.hpp>
#include <opencv2/core.hpp>
#include <Eigen/LU>
#include <Eigen/SVD>
#include <algorithm>
#include <cmath>
#include <numeric>

namespace vecto::motion_analysis {
namespace {
std::vector<cv::Point2d> points(const std::vector<Eigen::Vector2d>& values) {
  std::vector<cv::Point2d> result; result.reserve(values.size());
  for (const auto& v : values) result.emplace_back(v.x(), v.y());
  return result;
}
Eigen::Matrix3d matrix(const cv::Mat& m) {
  Eigen::Matrix3d r;
  for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) r(i, j) = m.at<double>(i, j);
  return r;
}
// Deterministic RANSAC sampling: every robust fit starts from the same generator state.
void seed() { cv::theRNG().state = 0x5eed5eed5eedULL; }
// Torr's GRIC (r = 4 data dimensions of a correspondence): residuals e (px), noise sigma (px),
// model manifold dimension d and parameter count k.
double gric(const std::vector<double>& e, double sigma, double d, double k) {
  const double n = double(e.size()), r = 4, lambda3 = 2;
  double sum = 0;
  for (const double v : e) sum += std::min(v * v / (sigma * sigma), lambda3 * (r - d));
  return sum + std::log(r) * d * n + std::log(r * n) * k;
}
double median(std::vector<double> v) {
  if (v.empty()) return 0;
  const auto mid = v.begin() + std::ptrdiff_t(v.size() / 2);
  std::nth_element(v.begin(), mid, v.end());
  return *mid;
}
Eigen::Vector3d ray(const Eigen::Vector2d& n) { return Eigen::Vector3d(n.x(), n.y(), 1).normalized(); }
// Kabsch: the rotation taking rays `a` onto rays `b` (weighted least squares).
Eigen::Matrix3d kabsch(const std::vector<Eigen::Vector3d>& a, const std::vector<Eigen::Vector3d>& b, const std::vector<std::size_t>& use) {
  Eigen::Matrix3d h = Eigen::Matrix3d::Zero();
  for (const auto i : use) h += b[i] * a[i].transpose();
  const Eigen::JacobiSVD<Eigen::Matrix3d> svd(h, Eigen::ComputeFullU | Eigen::ComputeFullV);
  Eigen::Matrix3d d = Eigen::Matrix3d::Identity();
  d(2, 2) = (svd.matrixU() * svd.matrixV().transpose()).determinant() < 0 ? -1 : 1;
  return svd.matrixU() * d * svd.matrixV().transpose();
}
} // namespace

TwoView two_view(const std::vector<Eigen::Vector2d>& a, const std::vector<Eigen::Vector2d>& b, double focal_px, double threshold_px) {
  TwoView result;
  if (a.size() < 8 || a.size() != b.size()) return result;
  const auto pa = points(a), pb = points(b);
  const double threshold = threshold_px / focal_px;
  const cv::Mat identity = cv::Mat::eye(3, 3, CV_64F);
  seed();
  cv::Mat e_mask, h_mask;
  const cv::Mat e = cv::findEssentialMat(pa, pb, identity, cv::RANSAC, .999, threshold, 2000, e_mask);
  seed();
  const cv::Mat h = cv::findHomography(pa, pb, cv::RANSAC, threshold, h_mask, 2000, .999);
  // GRIC over every correspondence, residuals in px.
  std::vector<double> essential_error(a.size(), 1e6), homography_error(a.size(), 1e6);
  if (e.rows == 3 && e.cols == 3) {
    const Eigen::Matrix3d m = matrix(e);
    for (std::size_t i = 0; i < a.size(); ++i) {
      const Eigen::Vector3d x(a[i].x(), a[i].y(), 1), y(b[i].x(), b[i].y(), 1);
      const Eigen::Vector3d fx = m * x, fty = m.transpose() * y;
      const double num = y.dot(fx), den = fx.x() * fx.x() + fx.y() * fx.y() + fty.x() * fty.x() + fty.y() * fty.y();
      essential_error[i] = den > 0 ? std::abs(num) / std::sqrt(den) * focal_px : 1e6;
    }
    result.essential_inliers = std::size_t(cv::countNonZero(e_mask));
  }
  if (h.rows == 3 && h.cols == 3) {
    const Eigen::Matrix3d m = matrix(h);
    const Eigen::FullPivLU<Eigen::Matrix3d> lu(m);
    const Eigen::Matrix3d inverse = lu.isInvertible() ? Eigen::Matrix3d(lu.inverse()) : Eigen::Matrix3d::Zero();
    std::vector<double> transfer(a.size(), 1e6);
    for (std::size_t i = 0; i < a.size(); ++i) {
      const Eigen::Vector3d x = m * Eigen::Vector3d(a[i].x(), a[i].y(), 1), y = inverse * Eigen::Vector3d(b[i].x(), b[i].y(), 1);
      if (!(std::abs(x.z()) > 1e-12) || !(std::abs(y.z()) > 1e-12)) continue;
      const double forward = (x.head<2>() / x.z() - b[i]).squaredNorm(), backward = (y.head<2>() / y.z() - a[i]).squaredNorm();
      transfer[i] = std::sqrt(forward) * focal_px;
      // The joint-space (4-D) distance of a correspondence to the homography, first order: the
      // symmetric transfer error / 2, on the same noise scale as the essential model's Sampson
      // distance (review m7: a one-way transfer error is about sqrt(2) larger for the same noise).
      homography_error[i] = std::sqrt((forward + backward) / 4) * focal_px;
    }
    result.homography_inliers = std::size_t(cv::countNonZero(h_mask));
    std::vector<double> inlier_errors;
    for (std::size_t i = 0; i < a.size(); ++i) if (h_mask.at<unsigned char>(int(i))) inlier_errors.push_back(transfer[i]);
    result.transfer = median(std::move(inlier_errors));
  }
  const double sigma = std::max(.5, threshold_px / 2);
  result.gric_essential = gric(essential_error, sigma, 3, 5);
  result.gric_homography = gric(homography_error, sigma, 2, 8);
  if (e.rows != 3 || e.cols != 3 || result.essential_inliers < 8) return result;
  cv::Mat r, t, pose_mask = e_mask.clone();
  const int good = cv::recoverPose(e, pa, pb, identity, r, t, pose_mask);
  if (good < 8) return result;
  result.rotation = matrix(r);
  result.translation = Eigen::Vector3d(t.at<double>(0), t.at<double>(1), t.at<double>(2)).normalized();
  std::vector<double> angles;
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (!pose_mask.at<unsigned char>(int(i))) continue;
    result.inliers.push_back(std::uint32_t(i));
    const double c = std::clamp((result.rotation * ray(a[i])).dot(ray(b[i])), -1., 1.);
    angles.push_back(std::acos(c) * kDegrees);
  }
  result.parallax = median(std::move(angles));
  result.essential = true;
  return result;
}

std::optional<Eigen::Vector3d> triangulate(const std::vector<const SolvePose*>& poses, const std::vector<Eigen::Vector2d>& normalised) {
  if (poses.size() < 2 || poses.size() != normalised.size()) return std::nullopt;
  Eigen::MatrixXd a(2 * poses.size(), 4);
  for (std::size_t i = 0; i < poses.size(); ++i) {
    Eigen::Matrix<double, 3, 4> p;
    p.leftCols<3>() = poses[i]->rotation(); p.col(3) = poses[i]->translation();
    a.row(Eigen::Index(2 * i)) = normalised[i].x() * p.row(2) - p.row(0);
    a.row(Eigen::Index(2 * i + 1)) = normalised[i].y() * p.row(2) - p.row(1);
  }
  const Eigen::JacobiSVD<Eigen::MatrixXd> svd(a, Eigen::ComputeFullV);
  const Eigen::Vector4d x = svd.matrixV().col(3);
  if (std::abs(x(3)) < 1e-12) return std::nullopt;
  const Eigen::Vector3d point = x.head<3>() / x(3);
  if (!point.allFinite()) return std::nullopt;
  return point;
}

PnP solve_pnp(const std::vector<Eigen::Vector3d>& world, const std::vector<Eigen::Vector2d>& normalised, double focal_px, double threshold_px) {
  PnP result;
  if (world.size() < 6 || world.size() != normalised.size()) return result;
  std::vector<cv::Point3d> object; object.reserve(world.size());
  for (const auto& w : world) object.emplace_back(w.x(), w.y(), w.z());
  const auto image = points(normalised);
  cv::Mat rvec, tvec, inliers;
  seed();
  const bool ok = cv::solvePnPRansac(object, image, cv::Mat::eye(3, 3, CV_64F), cv::noArray(), rvec, tvec, false, 300,
                                     float(threshold_px / focal_px), .999, inliers, cv::SOLVEPNP_AP3P);
  if (!ok || inliers.rows < 6) return result;
  cv::Mat r;
  cv::Rodrigues(rvec, r);
  result.rotation = matrix(r);
  result.translation = {tvec.at<double>(0), tvec.at<double>(1), tvec.at<double>(2)};
  // The inliers of the pose returned, recounted: OpenCV refits the RANSAC inliers after the sample and keeps
  // their mask, and on a nearly planar distant scene that refit (or the minimal solver's twin, landmarks
  // behind the camera reprojecting onto the same image points) can leave a pose few of them fit. Only
  // correspondences in front of it within the threshold count, so such a pose fails here and the caller
  // starts from a neighbour.
  const double threshold = threshold_px / focal_px;
  for (std::uint32_t i = 0; i < world.size(); ++i) {
    const Eigen::Vector3d c = result.rotation * world[i] + result.translation;
    if (c.z() > 1e-12 && (c.head<2>() / c.z() - normalised[i]).norm() <= threshold) result.inlier_indices.push_back(i);
  }
  result.inliers = result.inlier_indices.size();
  result.ok = result.inliers >= 6 && result.rotation.allFinite() && result.translation.allFinite();
  return result;
}

std::optional<Rotation> align_rays(const std::vector<Eigen::Vector3d>& from, const std::vector<Eigen::Vector2d>& to, double focal_px,
                                   double threshold_px, std::size_t minimum) {
  if (from.size() < std::max<std::size_t>(minimum, 2) || from.size() != to.size()) return std::nullopt;
  std::vector<Eigen::Vector3d> ra, rb;
  for (std::size_t i = 0; i < from.size(); ++i) { ra.push_back(from[i].normalized()); rb.push_back(ray(to[i])); }
  const double threshold = threshold_px / focal_px;
  const auto inliers_of = [&](const Eigen::Matrix3d& r) {
    std::vector<std::size_t> use;
    for (std::size_t i = 0; i < ra.size(); ++i) {
      const Eigen::Vector3d p = r * ra[i];
      if (p.z() > 1e-9 && (p.head<2>() / p.z() - to[i]).norm() <= threshold) use.push_back(i);
    }
    return use;
  };
  cv::RNG rng(0x5eedULL);
  std::vector<std::size_t> best;
  for (int iteration = 0; iteration < 300; ++iteration) {
    const auto i = std::size_t(rng.uniform(0, int(ra.size()))), j = std::size_t(rng.uniform(0, int(ra.size())));
    if (i == j || ra[i].cross(ra[j]).norm() < 1e-3) continue;
    auto use = inliers_of(kabsch(ra, rb, {i, j}));
    if (use.size() > best.size()) best = std::move(use);
  }
  if (best.size() < minimum) return std::nullopt;
  Rotation result{kabsch(ra, rb, best), 0};
  for (int refine = 0; refine < 3; ++refine) {
    auto use = inliers_of(result.rotation);
    if (use.size() < minimum) break;
    result.rotation = kabsch(ra, rb, use);
    best = std::move(use);
  }
  result.inliers = best.size();
  return result;
}

std::optional<Rotation> rotation_between(const std::vector<Eigen::Vector2d>& a, const std::vector<Eigen::Vector2d>& b, double focal_px,
                                         double threshold_px, std::size_t minimum) {
  std::vector<Eigen::Vector3d> rays;
  for (const auto& p : a) rays.push_back(ray(p));
  return align_rays(rays, b, focal_px, threshold_px, minimum);
}

double rotation_fit_ratio(const Reconstruction& rec, const SolveData& data, const std::vector<std::uint32_t>& keyframes) {
  double rotation{}, homography{};
  std::uint32_t previous = data.frames;
  for (const auto k : keyframes) {
    if (!rec.poses[k].registered) continue;
    if (previous == data.frames) { previous = k; continue; }
    std::vector<Eigen::Vector2d> a, b;
    for (const auto o : data.by_frame[previous]) {
      const auto& ob = data.observations[o];
      if (const auto other = data.find(ob.track, k)) {
        a.push_back(rec.lens.normalise(ob.raw)); b.push_back(rec.lens.normalise(data.observations[*other].raw));
      }
    }
    const Eigen::Matrix3d relative = rec.poses[k].rotation() * rec.poses[previous].rotation().transpose();
    previous = k;
    if (a.size() < 16) continue;
    cv::Mat mask;
    seed();
    const cv::Mat h = cv::findHomography(points(a), points(b), cv::RANSAC, 2 * 2. / rec.lens.focal, mask, 2000, .999);
    if (h.rows != 3 || h.cols != 3) continue;
    const Eigen::Matrix3d free = matrix(h);
    for (std::size_t i = 0; i < a.size(); ++i) {
      if (!mask.at<unsigned char>(int(i))) continue;
      const Eigen::Vector3d x(a[i].x(), a[i].y(), 1);
      const Eigen::Vector3d hx = free * x, rx = relative * x;
      if (std::abs(hx.z()) < 1e-12 || rx.z() < 1e-12) continue;
      homography += (hx.head<2>() / hx.z() - b[i]).squaredNorm();
      rotation += (rx.head<2>() / rx.z() - b[i]).squaredNorm();
    }
  }
  return homography > 0 ? rotation / homography : 0;
}

core::CameraSolveConsensus consensus_check(const SolveData& data, const SolveLens& lens, std::stop_token stop) {
  core::CameraSolveConsensus result;
  result.erratic.assign(data.by_track.size(), false);
  if (data.frames < 3) return result;
  std::vector<std::uint32_t> tests(data.by_track.size(), 0), outliers(data.by_track.size(), 0);
  const double threshold = std::max(1.5, .001 * data.diagonal());
  const double motion = std::max(6., .004 * data.diagonal());
  std::uint32_t i = 0;
  while (i + 1 < data.frames && !stop.stop_requested()) {
    // The pair partner: the first later frame (up to 12 ahead) with enough median image motion that
    // still shares at least 16 tracks.
    std::uint32_t j = 0;
    std::vector<std::uint32_t> shared;
    std::vector<Eigen::Vector2d> a, b;
    for (std::uint32_t k = i + 1; k < data.frames && k <= i + 12; ++k) {
      std::vector<std::uint32_t> s_k; std::vector<Eigen::Vector2d> a_k, b_k; std::vector<double> flow;
      for (const auto o : data.by_frame[i]) {
        const auto& ob = data.observations[o];
        if (const auto other = data.find(ob.track, k)) {
          s_k.push_back(ob.track);
          a_k.push_back(lens.normalise(ob.raw)); b_k.push_back(lens.normalise(data.observations[*other].raw));
          flow.push_back((data.observations[*other].raw - ob.raw).norm());
        }
      }
      if (s_k.size() < 16) break;
      j = k; shared = std::move(s_k); a = std::move(a_k); b = std::move(b_k);
      if (median(std::move(flow)) >= motion) break;
    }
    if (!j) { ++i; continue; }
    const auto pa = points(a), pb = points(b);
    const double normalised = threshold / lens.focal;
    cv::Mat f_mask, h_mask;
    seed();
    const cv::Mat f = cv::findFundamentalMat(pa, pb, cv::FM_RANSAC, normalised, .999, f_mask);
    seed();
    const cv::Mat h = cv::findHomography(pa, pb, cv::RANSAC, normalised, h_mask, 2000, .999);
    if (f.rows == 3 && f.cols == 3 && f_mask.rows == int(shared.size())) {
      ++result.pairs;
      for (std::size_t k = 0; k < shared.size(); ++k) {
        const bool fits = f_mask.at<unsigned char>(int(k)) || (h_mask.rows == int(shared.size()) && h_mask.at<unsigned char>(int(k)));
        ++tests[shared[k]];
        if (!fits) ++outliers[shared[k]];
      }
    }
    i = std::max(i + 1, (i + j) / 2 + 1);
  }
  for (std::size_t t = 0; t < tests.size(); ++t)
    result.erratic[t] = !data.manual[t] && tests[t] >= 2 && 2 * outliers[t] > tests[t];
  return result;
}
} // namespace vecto::motion_analysis
