// The camera solver (TRACK-003; motion-tracking.md 11.3-11.5): consensus check, model diagnosis,
// focal-length search, incremental reconstruction or the rotation-only camera, lens observability
// decisions and the honest outcome with its diagnostics.
#include "vecto/platform/environment.hpp"
#include "ceres_camera_solver.hpp"
#include "camera_bundle.hpp"
#include "camera_solve_geometry.hpp"
#include "camera_solve_incremental.hpp"
#include "camera_solve_chunks.hpp"
#include "camera_solve_lens.hpp"
#include "camera_solve_model.hpp"
#include "camera_solve_refine.hpp"
#include "camera_solve_report.hpp"
#include "camera_solve_rotation.hpp"
#include "vecto/core/work_pool.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <numeric>
#include <optional>
#include <stdexcept>

namespace vecto::motion_analysis {
namespace {
using core::CameraSolveOutcome;
constexpr unsigned kRefineThreads = 16; // the all-frame refinement's threads at most (within the admitted lanes)
// Keyframes of a focal length candidate's reconstruction. The growth keeps the winner's lens locked, so the
// window must determine it to well under 1 %: with 20 the dune shot's search ended at 1438 px (reference
// 1418), and the 4 px gate then rejected the periphery's wide-parallax observations at the ridge.
constexpr std::size_t kFocalWindow = 40;
constexpr std::array<double, 8> kFieldsOfView{40, 50, 60, 70, 80, 90, 100, 110}; // diagonal, degrees: the broad prior
// Barrel distortion levels of the initialisation (the corner's radial factor 1 - delta); candidates
// beyond |k1| 0.5 (a narrow lens with extreme corner distortion) are not tried.
constexpr std::array<double, 4> kDistortionLevels{0, .08, .16, .24};
constexpr double kMaxCandidateK1 = .5;
[[noreturn]] void stopped() { throw std::runtime_error("Camera solve stopped"); }
// VECTO_CAMERA_SOLVE_DUMP=<folder>: the solver's input as tracks.txt (a "width height frames tracks
// focal_prior" line, then one "track frame x y" line per observation in source px) and the
// consensus check's erratic tracks as erratic.txt, so other mappers can run on exactly this input
// (out/tracker-bench/solver).
void dump_problem(const core::CameraSolveProblem& problem, const std::vector<bool>& erratic) {
  const auto folder = vecto::platform::environment_value("VECTO_CAMERA_SOLVE_DUMP");
  if (!folder || folder->empty()) return;
  std::error_code error;
  std::filesystem::create_directories(*folder, error);
  std::ofstream tracks(std::filesystem::path(*folder) / "tracks.txt");
  tracks << problem.width << ' ' << problem.height << ' ' << problem.frames << ' ' << problem.tracks.size() << ' '
         << problem.focal_prior.value_or(0) << '\n';
  tracks.setf(std::ios::fixed);
  tracks.precision(3);
  for (std::size_t t = 0; t < problem.tracks.size(); ++t) {
    for (const auto& observation : problem.tracks[t].observations) {
      tracks << t << ' ' << observation.frame << ' ' << observation.position.x << ' ' << observation.position.y << '\n';
    }
  }
  std::ofstream flagged(std::filesystem::path(*folder) / "erratic.txt");
  for (std::size_t t = 0; t < erratic.size(); ++t) {
    if (erratic[t]) flagged << t << '\n';
  }
}
// Robust per-observation cost of a reconstruction over the observations on `frames` (unregistered
// frames, landmark-less tracks and gross residuals all count as the gate squared): the median, with
// the mean as a tie-break. The median compares how well candidate lenses fit the bulk of the
// observations; a mean is dominated by how many tracks a candidate's growth happened to triangulate,
// which let a wrong lens bending the scene win (review M2's wide-angle fixture).
double robust_cost(const Reconstruction& rec, const SolveData& data, const std::vector<std::uint32_t>& frames) {
  std::vector<double> costs;
  for (const auto f : frames)
    for (const auto o : data.by_frame[f]) {
      const double e = reprojection_error(rec, data, o);
      costs.push_back(std::isfinite(e) ? std::min(e * e, kInlierPx * kInlierPx) : kInlierPx * kInlierPx);
    }
  if (costs.empty()) return 1e9;
  const double mean = std::accumulate(costs.begin(), costs.end(), 0.) / double(costs.size());
  return solve_percentile(std::move(costs), .5) + 1e-3 * mean;
}
// The keyframes nearest (in order) to the initialisation pair: a candidate focal length's window.
std::vector<std::uint32_t> window(const std::vector<std::uint32_t>& keyframes, std::uint32_t a, std::uint32_t b, std::size_t size) {
  if (keyframes.size() <= size) return keyframes;
  const auto ia = std::size_t(std::ranges::find(keyframes, a) - keyframes.begin());
  const auto ib = std::size_t(std::ranges::find(keyframes, b) - keyframes.begin());
  const auto mid = (ia + ib) / 2;
  const auto first = std::min(keyframes.size() - size, mid > size / 2 ? mid - size / 2 : 0);
  return {keyframes.begin() + std::ptrdiff_t(first), keyframes.begin() + std::ptrdiff_t(first + size)};
}
class Solver final : public core::CameraSolver {
 public:
  void set_lanes(unsigned lanes) override { lanes_ = std::max(1u, lanes); }
  [[nodiscard]] core::CameraSolveConsensus consensus(const core::CameraSolveProblem& problem, std::stop_token stop) override {
    return consensus_check(solve_data(problem), initial_lens(problem), stop);
  }
  [[nodiscard]] core::CameraSolveResult solve(const core::CameraSolveProblem& problem, std::stop_token stop,
      const std::function<void(const core::CameraSolveStage&)>& progress) override;
  [[nodiscard]] std::string provenance() const override { return "vecto-camera-solve-1 (ceres 2.2.0, eigen 3.4.0, opencv 4.12.0)"; }
 private:
  static SolveLens initial_lens(const core::CameraSolveProblem& problem) {
    SolveLens lens;
    if (problem.known.known) {
      lens = SolveLens::of(problem.known);
      return lens;
    }
    const auto center = problem.center.value_or(core::Point{problem.width / 2., problem.height / 2.});
    lens.cx = center.x; lens.cy = center.y;
    lens.focal = problem.focal_prior.value_or(.5 * std::hypot(double(problem.width), double(problem.height)) / std::tan(35. / kDegrees));
    return lens;
  }
  unsigned lanes_{1};
};

core::CameraSolveResult Solver::solve(const core::CameraSolveProblem& problem, std::stop_token stop,
                                      const std::function<void(const core::CameraSolveStage&)>& progress) {
  const auto began = std::chrono::steady_clock::now();
  const bool trace = vecto::platform::environment_set("VECTO_CAMERA_SOLVE_TRACE");
  const auto stage = [&](std::string label, double fraction) {
    if (stop.stop_requested()) stopped();
    if (trace) std::fprintf(stderr, "camera solve %.2f s: %s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count(), label.c_str());
    if (progress) progress({std::move(label), fraction});
  };
  core::CameraSolveResult result;
  auto& solve = result.solve;
  solve.settings = problem.settings;
  // Refine solves with the accepted solve's mode (Auto or Rotation Only) and records it: Refine is an
  // input of this run, not a different model, so choosing it never makes the result outdated (m5).
  const bool refine = problem.settings.mode == core::CameraSolveMode::refine;
  const auto base_mode = refine && problem.warm ? problem.warm->mode : problem.settings.mode;
  solve.settings.mode = base_mode;
  const auto lens0 = initial_lens(problem);
  LensPlan plan{problem.known.known, problem.focal_prior, problem.focal_prior ? problem.focal_prior_sigma : 1., problem.settings.estimate_distortion};
  // 1. Consensus ("find erratic"): inconsistent automatic tracks leave the solve (kept in the document).
  stage("Checking track consistency", .02);
  const auto all = solve_data(problem);
  const auto consensus = consensus_check(all, lens0, stop);
  dump_problem(problem, consensus.erratic);
  const auto data = solve_data(problem, &consensus.erratic);
  const auto keyframes = select_keyframes(data, 150);
  // The learned front end (matched frames between seeded ones): registrations also try the neighbour's pose,
  // and one all-frame refinement (a second added nothing on the dune shot, and the final one bent it).
  const bool learned = learned_layout(data);
  if (trace && !keyframes.empty()) {
    std::fprintf(stderr, "camera solve keyframes: %zu over frames %u-%u\n", keyframes.size(), keyframes.front(), keyframes.back());
  }
  solve.diagnostics.frames = problem.frames;
  Reconstruction rec;
  rec.lens = lens0;
  CameraSolveOutcome outcome = CameraSolveOutcome::camera_and_depth;
  std::string message;
  LensDecision lens_decision;
  std::size_t readmitted{};
  Diagnosis diagnosis;
  bool solved = false;
  const auto focals = [&] {
    std::vector<double> values;
    if (plan.known || plan.prior) values.push_back(lens0.focal);
    else for (const double fov : kFieldsOfView) values.push_back(.5 * data.diagonal() / std::tan(.5 * fov / kDegrees));
    return values;
  }();
  // Lens candidates of the initialisation: the focal lengths and, with Estimate Distortion, barrel
  // distortion levels (the frame corner's radial factor 1 - delta at that focal length), so strongly
  // distorted wide-angle footage starts in its own basin instead of a pinhole that bends the scene to
  // fit the distortion (review M2).
  struct LensCandidate final { double focal, k1, k2{}; };
  const auto candidates = [&] {
    std::vector<LensCandidate> values;
    for (const double focal : focals) {
      if (!plan.distortion || plan.known) { values.push_back({focal, lens0.k1}); continue; }
      const double corner = .5 * data.diagonal() / focal;  // the corner's normalised radius
      for (const double delta : kDistortionLevels)
        if (const double k1 = -delta / (corner * corner); std::abs(k1) <= kMaxCandidateK1) values.push_back({focal, k1});
    }
    return values;
  }();
  // Refine (spec 11.3, 11.5): the accepted solution is the start instead of a new initialisation; its
  // gauge, cameras and landmarks carry over, new tracks and frames join it.
  bool refined = false;
  std::string refine_note;
  std::optional<Diagnosis> diagnosed;
  if (refine) {
    if (!problem.warm) throw std::runtime_error("Refine needs an accepted camera solve");
    stage("Starting from the accepted solution", .1);
    auto warm = warm_start(rec, data, *problem.warm, plan.known);
    refined = warm.applied;
    // Every warm camera passes the registration gate against the current tracks or is registered anew (a
    // camera whose observations were disabled or moved since must never be published unsupported).
    if (refined) (void)regate_frames(rec, data, lanes_, stop, "warm cameras", trace, learned);
    // Refine rests on the current tracks' evidence exactly as a fresh solve does (review M5): their
    // motion diagnosis must support the accepted camera model (depth or rotation only), and the lens
    // decision runs again on the refined keyframes below, so a result is never more confident than the
    // same gates allow (an Ambiguous lens stays Ambiguous without new evidence).
    if (refined && keyframes.size() < 2) { refined = false; warm.reason = "too few frames share enough tracks"; }
    if (refined) {
      stage("Diagnosing camera motion", .12);
      diagnosed = diagnose(data, lens0, keyframes, stop);
      const bool rotation_evidence = base_mode == core::CameraSolveMode::rotation_only || !diagnosed->init;
      if (rotation_evidence != rec.rotation_only) {
        refined = false;
        warm.reason = rotation_evidence ? "these tracks show too little parallax for its depth" : "these tracks show parallax its rotation-only camera lacks";
      }
    }
    if (refined) {
      diagnosis = *diagnosed;
      solved = true;
    } else {
      refine_note = "the accepted solution did not apply to these tracks (" + warm.reason + "): solved from a new initialisation";
      rec = Reconstruction{}; rec.lens = lens0;
    }
  }
  if (refined) {
    stage("Refining the accepted solution", .3);
  } else if (keyframes.size() < 2) {
    outcome = CameraSolveOutcome::insufficient;
    message = "too few frames share enough tracks";
  } else {
    if (!diagnosed) { stage("Diagnosing camera motion", .08); diagnosed = diagnose(data, lens0, keyframes, stop); }
    diagnosis = *diagnosed;
    const bool rotation = base_mode == core::CameraSolveMode::rotation_only || !diagnosis.init;
    if (!rotation) {
      // 2. Focal length search over the broad prior (each candidate a windowed keyframe reconstruction
      // with the focal length released; the best robust fit wins), then the full keyframe solve.
      stage("Estimating focal length", .15);
      const auto& init = *diagnosis.init;
      const auto local = window(keyframes, init.a, init.b, kFocalWindow);
      std::vector<double> costs(candidates.size(), 1e9);
      std::vector<LensCandidate> converged(candidates.size(), {0, 0, 0});
      const auto evaluate = [&](std::size_t i) {
        if (stop.stop_requested()) return;
        Reconstruction candidate; candidate.lens = lens0; candidate.lens.focal = candidates[i].focal; candidate.lens.k1 = candidates[i].k1;
        auto pair = init;
        std::vector<Eigen::Vector2d> a, b;
        for (const auto t : pair.tracks) {
          a.push_back(candidate.lens.normalise(data.observations[*data.find(t, init.a)].raw));
          b.push_back(candidate.lens.normalise(data.observations[*data.find(t, init.b)].raw));
        }
        pair.view = two_view(a, b, candidate.lens.focal, 2);
        if (!pair.view.essential) return;
        GrowOptions options; options.focal = !plan.known; options.focal_prior = plan.prior; options.focal_prior_sigma = plan.prior_sigma;
        // The candidate's k1 is a start, as its focal length is; k2 stays 0 (a 20-keyframe window does not
        // separate it from k1 and the focal length: the dune shot's best candidate ended at k2 0.043, and the
        // growth locked at that bent the model). Whether the complete model supports k2 is decide_lens's call.
        options.k1 = plan.distortion && !plan.known;
        if (!reconstruct_keyframes(candidate, data, local, pair, options, stop)) return;
        costs[i] = robust_cost(candidate, data, local); converged[i] = {candidate.lens.focal, candidate.lens.k1, candidate.lens.k2};
      };
      if (lanes_ > 1 && candidates.size() > 1) core::parallel_work(candidates.size(), candidates.size() * 65536, evaluate);
      else for (std::size_t i = 0; i < candidates.size(); ++i) evaluate(i);
      if (stop.stop_requested()) stopped();
      const auto best = std::size_t(std::ranges::min_element(costs) - costs.begin());
      if (trace)
        for (std::size_t i = 0; i < candidates.size(); ++i)
          std::fprintf(stderr, "  lens candidate f %.0f k1 %.3f -> f %.1f k1 %.3f k2 %.4f cost %.3f%s\n", candidates[i].focal, candidates[i].k1,
                       converged[i].focal, converged[i].k1, converged[i].k2, costs[i], i == best ? " (best)" : "");
      if (costs[best] < 1e9) {
        rec.lens.focal = converged[best].focal; rec.lens.k1 = converged[best].k1; rec.lens.k2 = converged[best].k2;
        stage("Solving keyframes", .35);
        const auto refreshed = diagnose(data, rec.lens, keyframes, stop);
        if (refreshed.init) {
          // The lens stays at the focal search's estimate while the model grows and chunks join: released
          // on a partial model it wanders (the dune shot: 1466 -> 1721 -> 1388 px) and bends the model to
          // fit. Which intrinsics the complete model supports is decided afterwards (decide_lens), and the
          // all-frame adjustments release those under the prior.
          GrowOptions options;
          options.threads = std::min(lanes_, kRefineThreads);
          // The growth runs over the keyframes (VECTO_CAMERA_SOLVE_KEYFRAMES=dense, diagnostics: over every
          // matched frame of the learned front end, with the windowed local adjustment).
          const auto growth = growth_frames(data, keyframes);
          options.windowed = growth.size() > keyframes.size();
          options.second_start = learned;
          if (trace && options.windowed) std::fprintf(stderr, "camera solve growth: %zu matched frames\n", growth.size());
          solved = reconstruct_keyframes(rec, data, growth, *refreshed.init, options, stop);
          // Keyframes the reconstruction could not reach are solved as chunks and joined to it.
          if (solved) {
            const auto chunks = extend_with_chunks(rec, data, keyframes, options, stop, trace);
            if (trace && chunks.chunks) {
              std::fprintf(stderr, "camera solve chunks: %zu reconstructed, %zu joined, %zu keyframes added\n", chunks.chunks,
                           chunks.joined, chunks.keyframes);
            }
          }
          diagnosis.essential_pairs = std::max(diagnosis.essential_pairs, refreshed.essential_pairs);
        }
      }
      if (!solved) { outcome = CameraSolveOutcome::insufficient; message = "no initial frame pair could be reconstructed"; }
    } else {
      // The rotation-only camera: a focal search over chained keyframe rotations.
      stage("Solving rotation-only camera", .2);
      std::vector<double> costs(focals.size(), 1e9), converged(focals.size(), 0);
      const auto evaluate = [&](std::size_t i) {
        if (stop.stop_requested()) return;
        Reconstruction candidate; candidate.lens = lens0; candidate.lens.focal = focals[i];
        if (!reconstruct_rotation(candidate, data, keyframes, {!plan.known, false, plan.prior, plan.prior_sigma}, stop)) return;
        costs[i] = robust_cost(candidate, data, keyframes); converged[i] = candidate.lens.focal;
      };
      if (lanes_ > 1 && focals.size() > 1) core::parallel_work(focals.size(), focals.size() * 65536, evaluate);
      else for (std::size_t i = 0; i < focals.size(); ++i) evaluate(i);
      if (stop.stop_requested()) stopped();
      const auto best = std::size_t(std::ranges::min_element(costs) - costs.begin());
      if (costs[best] < 1e9) {
        rec.lens.focal = converged[best];
        solved = reconstruct_rotation(rec, data, keyframes, {!plan.known, false, plan.prior, plan.prior_sigma}, stop);
      }
      if (!solved) { outcome = CameraSolveOutcome::insufficient; message = "keyframe rotations do not chain"; }
    }
  }
  if (solved) {
    // 3. Lens observability on the keyframes (the periphery re-admitted under a released lens), then
    // every frame, the final bounded adjustment and the lens uncertainty of that final estimate.
    stage("Estimating lens", .5);
    const auto registered_keyframes = [&] {
      std::vector<std::uint32_t> frames;
      for (const auto k : keyframes) if (rec.poses[k].registered) frames.push_back(k);
      return frames;
    };
    const auto lens_before = rec.lens;
    lens_decision = decide_lens(rec, data, plan, registered_keyframes(), lanes_, stop);
    if (stop.stop_requested()) stopped();
    if (trace)
      std::fprintf(stderr, "camera solve lens decision: f %.1f -> %.1f, k1 %.4f -> %.4f, k2 %.4f -> %.4f\n", lens_before.focal, rec.lens.focal, lens_before.k1,
                   rec.lens.k1, lens_before.k2, rec.lens.k2);
    // After each outlier rejection the registration gate runs again (spec 11.5: a published camera is supported).
    const auto reject = [&](const char* step) {
      (void)reject_outliers(rec, data, kInlierPx);
      (void)regate_frames(rec, data, lanes_, stop, step, trace, learned);
    };
    stage("Registering frames", .6);
    const unsigned threads = std::min(lanes_, kRefineThreads);
    BundleOptions intrinsics;
    intrinsics.focal = lens_decision.focal_released; intrinsics.k1 = lens_decision.k1_released; intrinsics.k2 = lens_decision.k2_released;
    intrinsics.focal_prior = plan.prior; intrinsics.focal_prior_sigma = plan.prior_sigma;
    const int rounds = learned ? 1 : 2;
    for (int round = 0; round < rounds; ++round) {
      register_frames(rec, data, lanes_, stop, learned);
      if (!rec.rotation_only) (void)triangulate_tracks(rec, data, kTriangulationAngle);
      // Observations the keyframe stage rejected under an earlier lens get their chance under this one.
      readmitted += readmit_observations(rec, data, kInlierPx, kTriangulationAngle);
      if (stop.stop_requested()) stopped();
      stage("Refining all frames", .68 + .1 * round);
      reject(round ? "round 2, before adjustment" : "round 1, before adjustment");
      (void)refine_all(rec, data, intrinsics, round ? 25 : 40, stop, threads);
      if (stop.stop_requested()) stopped();
      reject(round ? "round 2, after adjustment" : "round 1, after adjustment");
    }
    readmitted += readmit_observations(rec, data, kInlierPx, kTriangulationAngle);
    if (!learned) {
      reject("final, before adjustment");
      (void)refine_all(rec, data, intrinsics, 15, stop, threads);
      if (stop.stop_requested()) stopped();
    }
    reject("final");
    // All frames can pull a released focal length far from its prior where the keyframes did not (the
    // dune shot: 1453 px prior, 3890 px after this refinement). Beyond kPriorSigmas the prior is the
    // better estimate: the focal length is locked there and the frames adjusted once more.
    if (intrinsics.focal && plan.prior && *plan.prior > 0 &&
        std::abs(std::log(rec.lens.focal / *plan.prior)) > kPriorSigmas * plan.prior_sigma) {
      if (trace) std::fprintf(stderr, "camera solve lens: f %.1f beyond the prior %.1f, locked there\n", rec.lens.focal, *plan.prior);
      rec.lens.focal = *plan.prior;
      intrinsics.focal = false;
      lens_decision.focal_released = false;
      lens_decision.focal_observable = false;
      (void)refine_all(rec, data, intrinsics, 25, stop, threads);
      if (stop.stop_requested()) stopped();
      reject("final, focal locked at the prior");
    }
    // The uncertainty of the reported (final) lens: the jackknife over the final keyframes, warm-started.
    // A coupled lens keeps the keyframe decision's spread of the distortion model (the outcome is
    // Ambiguous; the locked model's spread would describe a lens nobody reports).
    if ((intrinsics.focal || intrinsics.k1 || intrinsics.k2) && !lens_decision.coupled) {
      stage("Estimating lens uncertainty", .9);
      const auto spread = lens_jackknife(rec, data, intrinsics, registered_keyframes(), lanes_, stop);
      if (stop.stop_requested()) stopped();
      gate_lens(lens_decision, spread, rec.lens.focal);
      if (trace)
        std::fprintf(stderr, "camera solve lens (final): f %.1f ±%.1f k1 %.4f ±%.4f k2 %.4f ±%.4f (%u groups)%s\n", rec.lens.focal, spread.focal,
                     rec.lens.k1, spread.k1, rec.lens.k2, spread.k2, spread.groups, lens_decision.coupled ? " coupled" : "");
    }
  }
  stage("Diagnostics", .95);
  // 4. Results, diagnostics and the honest outcome (spec 11.5, 12.4).
  report_solve(result, {problem, data, rec, consensus, plan, lens_decision, keyframes, diagnosis.parallax, readmitted, solved, trace, outcome,
                        std::move(message)});
  solve.diagnostics.refined = refined;
  if (!refine_note.empty()) solve.message += (solve.message.empty() ? "" : "; ") + refine_note;
  solve.diagnostics.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
  return result;
}
} // namespace

void install_ceres_camera_solver() {
  core::install_camera_solver([] { return std::make_unique<Solver>(); });
}
} // namespace vecto::motion_analysis
