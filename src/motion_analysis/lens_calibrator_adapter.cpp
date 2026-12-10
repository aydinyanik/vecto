// The LensCalibrator (TRACK-004 T4b; motion-tracking.md 11.4): detection (opencv_calibration_target),
// then the staged fit on the shared lens equation (lens_calibration_fit): focal length first (from the
// closed-form estimate and a few fixed candidates), then k1, k2, the principal point, the tangential
// terms and k3, each released only when the coverage supports it and the data determines the released
// set (lens_calibration.hpp: kCalibrationDistortionLimitPx on the frame edge, kCalibrationCenterLimitPx);
// otherwise it stays locked and the result says why. Held-out frames are re-posed with the lens fixed.
#include "ceres_camera_solver.hpp"
#include "lens_calibration_fit.hpp"
#include "opencv_calibration_target.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/lens_calibrator.hpp"
#include <ceres/rotation.h>
#include <opencv2/calib3d.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <numbers>
#include <stdexcept>

namespace vecto::motion_analysis {
namespace {
using core::CalibrationTerm;
using core::CalibrationTermState;
struct Stage final { CalibrationTerm term; std::array<Intrinsic, 2> parameters; std::size_t count; };
constexpr std::array<Stage, 5> kStages{{{CalibrationTerm::k1, {k1, k1}, 1},
                                        {CalibrationTerm::k2, {k2, k2}, 1},
                                        {CalibrationTerm::principal_point, {cx_rel, cy_rel}, 2},
                                        {CalibrationTerm::tangential, {p1, p2}, 2},
                                        {CalibrationTerm::k3, {k3, k3}, 1}}};
std::size_t index(CalibrationTerm term) { return static_cast<std::size_t>(term); }
bool user_locked(const core::CalibrationLocks& locks, CalibrationTerm term) {
  switch (term) {
    case CalibrationTerm::k2: return locks.k2;
    case CalibrationTerm::k3: return locks.k3;
    case CalibrationTerm::principal_point: return locks.principal_point;
    case CalibrationTerm::tangential: return locks.tangential;
    default: return false;
  }
}
// The projected normalised radius (|F(x)|, where the Brown terms act) of the frame corner farthest
// from the principal point.
double corner_radius(const CalibrationFit& fit, double width, double height) {
  const auto lens = fit.lens();
  const auto terms = lens.terms();
  double best = 0;
  for (const core::Point corner : {core::Point{0, 0}, core::Point{width, 0}, core::Point{0, height}, core::Point{width, height}}) {
    const double u = (corner.x - lens.center.x) / lens.focal, v = (corner.y - lens.center.y) / lens.focal;
    double radius = std::hypot(u, v);
    if (const auto ideal = core::lens_undistort(lens.model, terms, u, v)) {
      double px{}, py{};
      core::lens_project(lens.model, (*ideal)[0], (*ideal)[1], px, py);
      radius = std::hypot(px, py);
    }
    best = std::max(best, radius);
  }
  return best;
}
// A term's 1-sigma effect (px) at the frame corner (radius `rho`) from the marginal covariance.
double term_effect(const std::array<std::array<double, intrinsic_count>, intrinsic_count>& c, CalibrationTerm term,
                   const CalibrationFit& fit, double rho) {
  const double f = fit.f0 * fit.in[focal_rel];
  const auto sigma = [&](Intrinsic i) { return std::sqrt(std::max(0., c[i][i])); };
  switch (term) {
    case CalibrationTerm::focal: return fit.f0 * sigma(focal_rel);
    case CalibrationTerm::k1: return f * sigma(k1) * std::pow(rho, 3);
    case CalibrationTerm::k2: return f * sigma(k2) * std::pow(rho, 5);
    case CalibrationTerm::k3: return f * sigma(k3) * std::pow(rho, 7);
    case CalibrationTerm::principal_point: return fit.f0 * std::max(sigma(cx_rel), sigma(cy_rel));
    case CalibrationTerm::tangential: return f * 3 * rho * rho * std::max(sigma(p1), sigma(p2));
  }
  return 0;
}
bool released(const CalibrationFit& fit, CalibrationTerm term) {
  for (const auto& stage : kStages) if (stage.term == term) return fit.released[stage.parameters[0]];
  return term == CalibrationTerm::focal;
}
using Covariance = std::array<std::array<double, intrinsic_count>, intrinsic_count>;
// How well the released terms are determined: the joint 1-sigma displacement of the released
// distortion terms (k1..p2, their correlations included, focal length and centre marginalised) at the
// worst of 32 points on the frame's edge, and the principal point's 1 sigma.
struct Determination final { double distortion{}, center{}; };
Determination determination(const Covariance& c, const CalibrationFit& fit, double width, double height) {
  Determination result;
  result.center = fit.f0 * std::sqrt(std::max({0., c[cx_rel][cx_rel], c[cy_rel][cy_rel]}));
  std::vector<Intrinsic> terms;
  for (const auto i : {k1, k2, k3, p1, p2}) if (fit.released[i]) terms.push_back(i);
  if (terms.empty()) return result;
  const auto lens = fit.lens();
  const auto lens_terms = lens.terms();
  for (int k = 0; k < 32; ++k) {
    const double t = (k % 8) / 8.;
    const core::Point raw = k < 8 ? core::Point{width * t, 0} : k < 16 ? core::Point{width, height * t}
                          : k < 24 ? core::Point{width * (1 - t), height} : core::Point{0, height * (1 - t)};
    const auto ideal = core::lens_undistort(lens.model, lens_terms, (raw.x - lens.center.x) / lens.focal, (raw.y - lens.center.y) / lens.focal);
    if (!ideal) continue;
    double x{}, y{};
    core::lens_project(lens.model, (*ideal)[0], (*ideal)[1], x, y);
    const double r2 = x * x + y * y;
    // d(raw px) / d(term) at this ray: f times the Brown–Conrady term's derivative.
    const auto gradient = [&](Intrinsic i) -> std::array<double, 2> {
      switch (i) {
        case k1: return {lens.focal * x * r2, lens.focal * y * r2};
        case k2: return {lens.focal * x * r2 * r2, lens.focal * y * r2 * r2};
        case k3: return {lens.focal * x * r2 * r2 * r2, lens.focal * y * r2 * r2 * r2};
        case p1: return {lens.focal * 2 * x * y, lens.focal * (r2 + 2 * y * y)};
        default: return {lens.focal * (r2 + 2 * x * x), lens.focal * 2 * x * y};
      }
    };
    double variance = 0;
    for (const auto a : terms)
      for (const auto b : terms) {
        const auto ga = gradient(a), gb = gradient(b);
        variance += (ga[0] * gb[0] + ga[1] * gb[1]) * c[a][b];
      }
    result.distortion = std::max(result.distortion, std::sqrt(std::max(0., variance)));
  }
  return result;
}
double tilt_degrees(const std::array<double, 6>& pose) {
  // The target normal (0, 0, 1) rotated into the camera; its angle to the optical axis.
  const double n[3] = {0, 0, 1};
  double r[3];
  ceres::AngleAxisRotatePoint(pose.data(), n, r);
  return std::acos(std::clamp(std::abs(r[2]), 0., 1.)) * 180 / std::numbers::pi;
}
// Distance (target units) from the camera to the target's centre.
double target_distance(const std::array<double, 6>& pose, core::Point centre) {
  const double c[3] = {centre.x, centre.y, 0};
  double r[3];
  ceres::AngleAxisRotatePoint(pose.data(), c, r);
  return std::hypot(r[0] + pose[3], r[1] + pose[4], r[2] + pose[5]);
}
std::vector<double> initial_focals(const core::CalibrationProblem& problem, const std::vector<core::Point>& layout, double f0) {
  std::vector<double> focals;
  if (problem.model == core::LensModelKind::brown_conrady) {
    try {
      std::vector<std::vector<cv::Point3f>> object;
      std::vector<std::vector<cv::Point2f>> image;
      for (const auto& d : problem.calibrate) {
        auto& o = object.emplace_back();
        auto& i = image.emplace_back();
        for (std::size_t k = 0; k < layout.size(); ++k) {
          o.emplace_back(float(layout[k].x), float(layout[k].y), 0.f);
          i.emplace_back(float(d.points[k].x - .5), float(d.points[k].y - .5));
        }
      }
      const cv::Mat k = cv::initCameraMatrix2D(object, image, cv::Size(int(problem.width), int(problem.height)), 1.);
      const double f = std::sqrt(k.at<double>(0, 0) * k.at<double>(1, 1)) / f0;
      if (std::isfinite(f) && f > .05 && f < 20) focals.push_back(f);
    } catch (const cv::Exception&) {}
    for (const double f : {.35, .5, .7, 1., 1.4}) focals.push_back(f);
  } else {
    // Down to a circular fisheye's (its image circle the frame's short side: about 0.18 of the long side).
    for (const double f : {.15, .2, .25, .35, .5, .7}) focals.push_back(f);
  }
  return focals;
}
std::string format(const char* pattern, double value) {
  char text[160];
  std::snprintf(text, sizeof text, pattern, value);
  return text;
}

class Calibrator final : public core::LensCalibrator {
 public:
  core::CalibrationFrameDetection detect(const core::ImagePixels& image, const core::CalibrationTarget& target) override {
    try {
      return detect_calibration_target(image, target);
    } catch (const cv::Exception&) {
      return {}; // OpenCV refused the frame: not found
    }
  }
  std::size_t detection_bytes(std::uint32_t width, std::uint32_t height, bool luma) const override {
    return calibration_detection_bytes(width, height, luma);
  }
  core::CalibrationResult calibrate(const core::CalibrationProblem& problem, std::stop_token stop) override {
    const auto began = std::chrono::steady_clock::now();
    auto result = run(problem, stop);
    result.provenance = provenance();
    result.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
    return result;
  }
  std::string provenance() const override {
    return "OpenCV 4.12.0 calib3d detection with full-resolution refinement; Ceres 2.2 staged adjustment on the shared lens equation";
  }

 private:
  static core::CalibrationResult run(const core::CalibrationProblem& problem, std::stop_token stop) {
    core::CalibrationResult result;
    const auto layout = core::calibration_target_layout(problem.target);
    const double width = problem.width, height = problem.height;
    if (layout.empty() || !(width > 0) || !(height > 0)) { result.message = "Set the target's columns, rows and spacing"; return result; }
    for (const auto* set : {&problem.calibrate, &problem.held_out})
      for (const auto& d : *set)
        if (d.points.size() != layout.size()) { result.message = "The detections do not match the target"; return result; }
    if (problem.calibrate.size() < core::kCalibrationMinFrames) {
      result.message = "Calibrate needs at least four frames that show the whole target";
      return result;
    }
    // Coverage of the calibration frames decides which terms can be released at all.
    core::CalibrationScan scan;
    scan.width = problem.width; scan.height = problem.height; scan.target = problem.target; scan.detections = problem.calibrate;
    const std::vector roles(scan.detections.size(), core::CalibrationFrameRole::calibrate);
    const auto coverage = core::calibration_coverage(scan, roles);
    const auto support = core::calibration_coverage_support(coverage);
    result.reach = coverage.reach;
    // 1. Focal length (principal point at the centre, no distortion) from the best start.
    CalibrationFit base;
    base.model = problem.model;
    base.f0 = std::max(width, height);
    base.c0x = width / 2; base.c0y = height / 2;
    base.released[focal_rel] = true;
    for (const auto& d : problem.calibrate) base.frames.push_back({&d, {}, false, {}});
    std::optional<CalibrationFit> best;
    std::size_t best_active = 0;
    double best_rms = 0;
    for (const double f : initial_focals(problem, layout, base.f0)) {
      auto trial = base;
      trial.in[focal_rel] = f;
      pose_calibration_frames(trial, layout);
      const auto active = std::size_t(std::ranges::count_if(trial.frames, [](const auto& frame) { return frame.active; }));
      if (active < core::kCalibrationMinFrames) continue;
      const auto report = adjust_calibration(trial, layout, stop, 40);
      if (!report.usable) continue;
      if (!best || active > best_active || (active == best_active && report.rms < best_rms)) {
        best = std::move(trial); best_active = active; best_rms = report.rms;
      }
    }
    if (!best) { result.message = "The target could not be posed in these frames (check its columns and rows)"; return result; }
    auto fit = std::move(*best);
    auto report = adjust_calibration(fit, layout, stop, 200);
    if (!report.usable) { result.message = "The adjustment did not converge"; return result; }
    result.terms[index(CalibrationTerm::focal)].state = CalibrationTermState::released;
    // 2. The terms in order, each kept only when every released term stays determined.
    for (const auto& stage : kStages) {
      auto& term = result.terms[index(stage.term)];
      if (user_locked(problem.locks, stage.term)) { term = {CalibrationTermState::locked_user, 0, "locked"}; continue; }
      if (const auto& missing = support[index(stage.term)]; !missing.empty()) {
        term = {CalibrationTermState::locked_coverage, 0, missing};
        continue;
      }
      auto trial = fit;
      for (std::size_t i = 0; i < stage.count; ++i) trial.released[stage.parameters[i]] = true;
      const auto tried = adjust_calibration(trial, layout, stop, 200);
      if (!tried.usable) { term = {CalibrationTermState::locked_ambiguous, 0, "the adjustment did not converge with it"}; continue; }
      const auto covariance = calibration_covariance(trial, layout);
      if (!covariance) { term = {CalibrationTermState::locked_ambiguous, 0, "not determined by these frames"}; continue; }
      const auto known = determination(*covariance, trial, width, height);
      // A clearly present term (3 sigma from zero; the principal point from the centre) may leave the
      // frame edge up to twice the limit uncertain: locking it would bias the lens by more.
      double z = 0;
      for (std::size_t i = 0; i < stage.count; ++i) {
        const auto parameter = stage.parameters[i];
        const double sigma = std::sqrt(std::max(0., (*covariance)[parameter][parameter]));
        if (sigma > 0) z = std::max(z, std::abs(trial.in[parameter]) / sigma);
      }
      const double allowance = z >= 3 ? 2 : 1;
      if (known.distortion > allowance * core::kCalibrationDistortionLimitPx) {
        term = {CalibrationTermState::locked_ambiguous, 0, format("not determined by these frames: ±%.2f px at the frame edge", known.distortion)};
        continue;
      }
      if (trial.released[cx_rel] && known.center > allowance * core::kCalibrationCenterLimitPx) {
        term = {CalibrationTermState::locked_ambiguous, 0, format("not determined by these frames: ±%.1f px", known.center)};
        continue;
      }
      if (!core::valid_tracking_lens(trial.lens(), width, height)) {
        term = {CalibrationTermState::locked_domain, 0, "the fitted distortion is not invertible over the whole frame"};
        continue;
      }
      fit = std::move(trial);
      report = tried;
      term = {CalibrationTermState::released, 0, {}};
    }
    const auto unposed = std::ranges::count_if(fit.frames, [](const auto& frame) { return !frame.active; });
    // 3. Outliers (a mis-refined point): observations beyond kCalibrationOutlierSigma robust sigmas are left
    //    out and the lens is adjusted once more with the same terms; a frame that would lose more than half
    //    of its points is left out whole (its pose would rest on too few).
    std::size_t outlier_frames = 0;
    {
      std::vector<double> lengths;
      for (const auto& frame : fit.frames)
        if (frame.active) for (const auto& e : calibration_errors(fit, frame, layout)) lengths.push_back(std::hypot(e.x, e.y));
      if (!lengths.empty()) {
        const auto middle = lengths.begin() + std::ptrdiff_t(lengths.size() / 2);
        std::nth_element(lengths.begin(), middle, lengths.end());
        // The median length of a 2-D Gaussian residual is 1.1774 sigma.
        result.outlier_limit_px = core::kCalibrationOutlierSigma * std::max(*middle / 1.1774, core::kCalibrationNoiseFloorPx);
        auto trial = fit;
        std::size_t dropped = 0;
        for (auto& frame : trial.frames) {
          if (!frame.active) continue;
          const auto errors = calibration_errors(trial, frame, layout);
          frame.excluded.assign(layout.size(), 0);
          std::size_t out = 0;
          for (std::size_t k = 0; k < errors.size(); ++k)
            if (std::hypot(errors[k].x, errors[k].y) > result.outlier_limit_px) { frame.excluded[k] = 1; ++out; }
          if (2 * out > layout.size()) { frame.active = false; ++outlier_frames; }
          dropped += out;
        }
        if (dropped) {
          const auto refit = adjust_calibration(trial, layout, stop, 200);
          if (refit.usable && core::valid_tracking_lens(trial.lens(), width, height)) {
            fit = std::move(trial); report = refit; result.outliers = dropped;
          } else outlier_frames = 0;
        }
      }
    }
    // 4. Uncertainties of the final model, the outcome.
    const auto covariance = calibration_covariance(fit, layout);
    const double rho = corner_radius(fit, width, height);
    if (covariance) {
      result.terms[index(CalibrationTerm::focal)].sigma_px = term_effect(*covariance, CalibrationTerm::focal, fit, rho);
      for (const auto& stage : kStages)
        if (released(fit, stage.term)) result.terms[index(stage.term)].sigma_px = term_effect(*covariance, stage.term, fit, rho);
      const auto known = determination(*covariance, fit, width, height);
      result.distortion_sigma_px = known.distortion;
      result.center_sigma_px = fit.released[cx_rel] ? known.center : 0;
    }
    result.lens = fit.lens();
    result.rms = report.rms;
    std::size_t tilted = 0;
    for (const auto& frame : fit.frames) tilted += frame.active && tilt_degrees(frame.pose) >= core::kCalibrationTiltMinDegrees ? 1 : 0;
    const double focal = result.lens.focal, focal_sigma = result.terms[index(CalibrationTerm::focal)].sigma_px;
    if (report.rms > core::kCalibrationPoorFitPx) {
      result.outcome = core::CalibrationOutcome::failed;
      result.message = format("The target does not fit the lens model (RMS %.2f px): check the target's columns and rows and the lens model, "
                              "or exclude blurred frames", report.rms);
    } else if (tilted < 2) {
      result.outcome = core::CalibrationOutcome::ambiguous;
      result.message = "The focal length cannot be told apart from the target's distance: film the target tilted 20–45° in several directions";
    } else if (!covariance || focal_sigma > core::kCalibrationFocalLimit * focal) {
      result.outcome = core::CalibrationOutcome::ambiguous;
      result.message = covariance ? format("The focal length is not determined by these frames (±%.1f px)", focal_sigma)
                                  : std::string("The focal length is not determined by these frames");
    } else if (problem.model == core::LensModelKind::brown_conrady && !released(fit, CalibrationTerm::k1)) {
      result.outcome = core::CalibrationOutcome::ambiguous;
      result.message = "The distortion was not measured: " + result.terms[index(CalibrationTerm::k1)].reason;
    } else if (!core::valid_tracking_lens(result.lens, width, height)) {
      result.outcome = core::CalibrationOutcome::failed;
      result.message = "The calibrated lens is not invertible over the whole frame";
    } else {
      result.outcome = core::CalibrationOutcome::calibrated;
    }
    const auto add = [&](const std::string& text) { result.message += (result.message.empty() ? "" : "; ") + text; };
    if (unposed > 0) add(std::to_string(unposed) + " frames could not be posed and were left out");
    if (result.outliers)
      add(std::to_string(result.outliers) + format(" points off by more than %.2f px (4 sigma) were left out", result.outlier_limit_px) +
          (outlier_frames ? ", with " + std::to_string(outlier_frames) + " frames that were mostly off" : std::string{}));
    // 5. Residuals per frame (calibration frames), then the held-out frames with the lens fixed.
    core::Point centre{};
    for (const auto& p : layout) { centre.x += p.x / double(layout.size()); centre.y += p.y / double(layout.size()); }
    double squared = 0;
    for (const auto& frame : fit.frames) {
      if (!frame.active) continue;
      const auto errors = calibration_errors(fit, frame, layout);
      double sum = 0;
      std::size_t used = 0;
      for (std::size_t k = 0; k < errors.size(); ++k) {
        if (frame.used(k)) { sum += errors[k].x * errors[k].x + errors[k].y * errors[k].y; ++used; }
        result.residuals.push_back({frame.detection->points[k], errors[k], frame.detection->frame, false, !frame.used(k)});
      }
      result.observations += used;
      result.frames.push_back({frame.detection->frame, false, used ? std::sqrt(sum / double(used)) : 0, tilt_degrees(frame.pose),
                               target_distance(frame.pose, centre)});
    }
    result.held_out_frames = problem.held_out.size();
    for (const auto& d : problem.held_out) {
      auto held = fit;
      held.frames = {{&d, {}, false, {}}};
      pose_calibration_frames(held, layout);
      // A held-out frame the calibrated lens cannot pose is evidence against the lens: counted and named.
      if (!held.frames.front().active || !adjust_calibration(held, layout, stop, 60, true).usable) { result.held_out_failed.push_back(d.frame); continue; }
      const auto& frame = held.frames.front();
      const auto errors = calibration_errors(held, frame, layout);
      double sum = 0;
      for (std::size_t k = 0; k < errors.size(); ++k) {
        sum += errors[k].x * errors[k].x + errors[k].y * errors[k].y;
        result.residuals.push_back({d.points[k], errors[k], d.frame, true});
      }
      squared += sum;
      result.held_out_observations += errors.size();
      result.frames.push_back({d.frame, true, errors.empty() ? 0 : std::sqrt(sum / double(errors.size())), tilt_degrees(frame.pose),
                               target_distance(frame.pose, centre)});
    }
    if (result.held_out_observations) result.held_out_rms = std::sqrt(squared / double(result.held_out_observations));
    if (const auto failed = result.held_out_failed.size(); failed) {
      std::string frames;
      for (const auto f : result.held_out_failed) frames += (frames.empty() ? "" : ", ") + std::to_string(f);
      if (failed == result.held_out_frames && result.outcome == core::CalibrationOutcome::calibrated) {
        result.outcome = core::CalibrationOutcome::ambiguous;
        add("None of the " + std::to_string(failed) + " held-out frames (" + frames +
            ") could be posed under the calibrated lens: it does not fit frames it did not see");
      } else {
        add(std::to_string(failed) + " of " + std::to_string(result.held_out_frames) + " held-out frames (" + frames +
            ") could not be posed under the calibrated lens");
      }
    }
    return result;
  }
};
} // namespace

void install_lens_calibrator_adapter() {
  core::install_lens_calibrator([] { return std::make_unique<Calibrator>(); });
}
} // namespace vecto::motion_analysis
