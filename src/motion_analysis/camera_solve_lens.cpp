#include "vecto/platform/environment.hpp"
#include "camera_solve_lens.hpp"
#include "camera_solve_incremental.hpp"
#include "vecto/core/work_pool.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace vecto::motion_analysis {
namespace {
bool tracing() { return vecto::platform::environment_set("VECTO_CAMERA_SOLVE_TRACE"); }
// Likelihood-ratio statistic of releasing one more intrinsic (b) over the nested model (a), on the
// same observations: 2 (cost_a - cost_b) / variance_b (chi^2, 1 dof under independent errors; the
// jackknife gates below carry the correlation).
double gain(const BundleReport& a, const BundleReport& b) {
  if (!a.usable || !b.usable || b.residuals <= 10) return 0;
  const double dof = std::max(1., double(2 * b.residuals) - double(b.parameters));
  const double variance = std::max(1e-12, 2 * b.final_cost / dof);
  return 2 * (a.final_cost - b.final_cost) / variance;
}
std::size_t inliers(const Reconstruction& rec) { return std::size_t(std::ranges::count(rec.inlier, true)); }
// Adjusts, then re-admits the observations the adjusted lens explains (the periphery rejected under
// the previous lens) and adjusts again, until few return; finally settles on the admitted set.
BundleReport adjust_readmitting(Reconstruction& rec, const SolveData& data, const BundleOptions& options, std::size_t& readmitted,
                                std::stop_token stop) {
  auto report = bundle_adjust(rec, data, options, stop);
  for (int round = 0; round < 4 && report.usable && !stop.stop_requested(); ++round) {
    const auto added = readmit_observations(rec, data, kInlierPx, kTriangulationAngle);
    (void)reject_outliers(rec, data, kInlierPx);
    readmitted += added;
    if (added * 500 <= inliers(rec)) break;
    report = bundle_adjust(rec, data, options, stop);
  }
  return bundle_adjust(rec, data, options, stop);
}
bool passes(const LensUncertainty& u, double focal) noexcept { return u.ok && u.focal <= kCoupledFocalSigma * focal && u.k1 <= kK1Sigma; }
} // namespace

LensUncertainty lens_jackknife(const Reconstruction& rec, const SolveData& data, const BundleOptions& model,
                               const std::vector<std::uint32_t>& frames, unsigned lanes, std::stop_token stop) {
  LensUncertainty result;
  if (!model.focal && !model.k1 && !model.k2) { result.ok = true; return result; }
  std::vector<bool> in_frames(rec.poses.size(), false);
  for (const auto f : frames) if (f < rec.poses.size() && rec.poses[f].registered) in_frames[f] = true;
  // Tracks with a landmark seen (as inliers) on the adjusted frames, ordered by their mean frame.
  std::vector<std::pair<double, std::uint32_t>> order;
  for (std::uint32_t t = 0; t < data.by_track.size(); ++t) {
    if (!rec.point_valid[t]) continue;
    double sum{}; std::size_t n{};
    for (const auto o : data.by_track[t]) {
      const auto frame = data.observations[o].frame;
      if (rec.inlier[o] && in_frames[frame]) { sum += frame; ++n; }
    }
    if (n >= 2) order.emplace_back(sum / double(n), t);
  }
  const auto groups = std::uint32_t(std::min<std::size_t>(kJackknifeGroups, order.size() / 20));
  if (groups < 4) return result;
  std::ranges::sort(order);
  std::vector<std::uint32_t> group_of(rec.points.size(), std::numeric_limits<std::uint32_t>::max());
  for (std::size_t i = 0; i < order.size(); ++i) group_of[order[i].second] = std::uint32_t(i * groups / order.size());
  std::vector<std::array<double, 3>> theta(groups);
  std::vector<char> good(groups, 0);
  const auto replicate = [&](std::size_t g) {
    if (stop.stop_requested()) return;
    Reconstruction r = rec;
    for (std::uint32_t t = 0; t < r.points.size(); ++t) if (group_of[t] == g) r.point_valid[t] = false;
    // Frames left with few observations are held (what remains of them still constrains the rest).
    std::vector<std::uint32_t> count(r.poses.size(), 0);
    for (std::uint32_t o = 0; o < data.observations.size(); ++o) {
      const auto& ob = data.observations[o];
      if (r.inlier[o] && r.point_valid[ob.track] && in_frames[ob.frame]) ++count[ob.frame];
    }
    BundleOptions options = model;
    options.frames.clear(); options.fixed_frames.clear();
    options.covariance = false; options.threads = 1; options.iterations = 40;
    for (const auto f : frames) if (in_frames[f]) (count[f] >= 12 ? options.frames : options.fixed_frames).push_back(f);
    const auto report = bundle_adjust(r, data, options, stop);
    if (!report.usable) return;
    theta[g] = {r.lens.focal, r.lens.k1, r.lens.k2};
    good[g] = 1;
  };
  if (lanes > 1) core::parallel_work(groups, std::size_t(groups) * 65536, replicate);
  else for (std::size_t g = 0; g < groups; ++g) replicate(g);
  if (stop.stop_requested() || std::ranges::count(good, 1) != std::ptrdiff_t(groups)) return result;
  std::array<double, 3> mean{};
  for (const auto& t : theta) for (std::size_t k = 0; k < 3; ++k) mean[k] += t[k] / double(groups);
  std::array<double, 3> variance{};
  double covariance{};
  for (const auto& t : theta) {
    for (std::size_t k = 0; k < 3; ++k) variance[k] += (t[k] - mean[k]) * (t[k] - mean[k]);
    covariance += (t[0] - mean[0]) * (t[1] - mean[1]);
  }
  const double factor = double(groups - 1) / double(groups); // delete-a-group jackknife (equal groups)
  result.ok = true;
  result.groups = groups;
  result.focal = model.focal ? std::sqrt(factor * variance[0]) : 0;
  result.k1 = model.k1 ? std::sqrt(factor * variance[1]) : 0;
  result.k2 = model.k2 ? std::sqrt(factor * variance[2]) : 0;
  result.correlation = variance[0] > 0 && variance[1] > 0 ? covariance / std::sqrt(variance[0] * variance[1]) : 0;
  return result;
}

void gate_lens(LensDecision& decision, const LensUncertainty& u, double focal) {
  decision.uncertainty = u;
  if (!decision.focal_released && !decision.k1_released) return;  // nothing estimated
  if (decision.k1_released && !passes(u, focal)) decision.coupled = true;
  if (decision.focal_released) decision.focal_observable = u.ok && u.focal <= kFocalRelativeSigma * focal;
}

LensDecision decide_lens(Reconstruction& rec, const SolveData& data, const LensPlan& plan, const std::vector<std::uint32_t>& frames,
                         unsigned lanes, std::stop_token stop) {
  LensDecision decision;
  if (plan.known) return decision;
  BundleOptions focal_only;
  focal_only.frames = frames;
  focal_only.focal = true; focal_only.focal_prior = plan.prior; focal_only.focal_prior_sigma = plan.prior_sigma;
  focal_only.iterations = 50;
  // The nested model: the same reconstruction with an undistorted lens (the keyframes may have grown
  // with k1 released), adjusted with the focal length alone.
  auto locked = rec;
  locked.lens.k1 = 0; locked.lens.k2 = 0;
  const auto a = bundle_adjust(locked, data, focal_only, stop);
  if (stop.stop_requested()) return decision;
  decision.focal_released = true;
  auto chosen = focal_only;
  if (plan.distortion && a.usable) {
    // The k1 model (k2 held at 0 until its own test), started from the grown lens's k1.
    auto candidate = rec;
    candidate.lens.k2 = 0;
    auto with_k1 = focal_only; with_k1.k1 = true;
    // The conditional (independent-observation) curvature only for the trace's comparison.
    with_k1.covariance = tracing();
    const auto b = bundle_adjust(candidate, data, with_k1, stop);
    with_k1.covariance = false;
    if (tracing() && b.covariance)
      std::fprintf(stderr, "camera solve lens: conditional curvature sigma f %.1f px, k1 %.4f (independent observations)\n",
                   std::sqrt((*b.covariance)(0, 0)), std::sqrt((*b.covariance)(1, 1)));
    decision.k1_gain = gain(a, b);
    if (decision.k1_gain > kLensChi2 && !stop.stop_requested()) {
      // The lens explains the periphery now: re-admit it before judging the lens (review M2).
      std::size_t readmitted{};
      const auto settled = adjust_readmitting(candidate, data, with_k1, readmitted, stop);
      // k2 only where k1 alone leaves a significant radial misfit and the tracks separate it.
      auto wider = candidate;
      auto with_k2 = with_k1; with_k2.k2 = true;
      const auto c = bundle_adjust(wider, data, with_k2, stop);
      decision.k2_gain = gain(settled, c);
      LensUncertainty spread;
      bool k2{};
      if (decision.k2_gain > kLensChi2 && !stop.stop_requested()) {
        std::size_t more = readmitted;
        (void)adjust_readmitting(wider, data, with_k2, more, stop);
        const auto u = lens_jackknife(wider, data, with_k2, frames, lanes, stop);
        if (tracing())
          std::fprintf(stderr, "camera solve lens: k2 test f %.1f ±%.1f k1 %.4f ±%.4f k2 %.4f ±%.4f (%u groups) gain %.1f\n",
                       wider.lens.focal, u.focal, wider.lens.k1, u.k1, wider.lens.k2, u.k2, u.groups, decision.k2_gain);
        if (passes(u, wider.lens.focal) && std::abs(wider.lens.k2) >= kK2Significance * u.k2) {
          k2 = true; spread = u; readmitted = more; candidate = std::move(wider); with_k1 = with_k2;
        }
      }
      if (!k2) spread = lens_jackknife(candidate, data, with_k1, frames, lanes, stop);
      if (tracing())
        std::fprintf(stderr, "camera solve lens: k1 0 f %.1f cost %.1f | released f %.1f ±%.1f k1 %.4f ±%.4f k2 %.4f rho %.3f (%u groups) "
                     "gain %.1f, %zu re-admitted\n", locked.lens.focal, a.final_cost, candidate.lens.focal, spread.focal, candidate.lens.k1,
                     spread.k1, candidate.lens.k2, spread.correlation, spread.groups, decision.k1_gain, readmitted);
      // A term resting on its bound (+-1) is not measured: every jackknife replicate sits on the bound
      // too, so its spread reads as zero. On the dune shot k1 ran to 1.0 and the long focal length
      // that compensated kept most frames from registering.
      const bool pinned = std::abs(candidate.lens.k1) >= kDistortionPinned || std::abs(candidate.lens.k2) >= kDistortionPinned;
      if (pinned && tracing()) {
        std::fprintf(stderr, "camera solve lens: distortion at its bound (k1 %.4f, k2 %.4f), kept at 0\n", candidate.lens.k1,
                     candidate.lens.k2);
      }
      if (!pinned && passes(spread, candidate.lens.focal)) {
        rec = std::move(candidate);
        decision.k1_released = true; decision.k2_released = k2; decision.uncertainty = spread; decision.readmitted = readmitted;
        chosen = with_k1;
      } else {
        decision.coupled = true;
        decision.uncertainty = spread;  // the spread that shows the coupling (of the distortion model)
      }
    }
  }
  if (stop.stop_requested()) return decision;
  if (!decision.k1_released) rec = std::move(locked);
  if (!decision.k1_released && !decision.coupled) decision.uncertainty = lens_jackknife(rec, data, focal_only, frames, lanes, stop);
  decision.focal_observable = decision.uncertainty.ok && decision.uncertainty.focal <= kFocalRelativeSigma * rec.lens.focal;
  // A released focal length beyond three sigma of its prior is a bias of the tracks (little parallax, a
  // moving subject), not a measurement, however steady the jackknife: on the dune shot the tracks
  // settled at 3890 px +- 268 against the AI model's 1453 px (reference 1406-1448 px).
  if (decision.focal_observable && plan.prior && *plan.prior > 0 &&
      std::abs(std::log(rec.lens.focal / *plan.prior)) > kPriorSigmas * plan.prior_sigma) {
    decision.focal_observable = false;
  }
  if (!decision.focal_observable) {
    decision.focal_released = false;
    // A metadata prior keeps a locked-parameter result; without one the focal length is ambiguous.
    if (plan.prior) {
      rec.lens.focal = *plan.prior;
      BundleOptions focal_locked = chosen; focal_locked.focal = false;
      (void)bundle_adjust(rec, data, focal_locked, stop);
    }
  }
  return decision;
}
} // namespace vecto::motion_analysis
