// Results, diagnostics and the honest outcome of a camera solve (TRACK-003; spec 11.4, 11.5, 12.4).
#include "camera_solve_report.hpp"
#include "camera_solve_geometry.hpp"
#include "camera_solve_incremental.hpp"
#include "camera_solve_rotation.hpp"
#include "camera_solve_shutter.hpp"
#include <cmath>
#include <numeric>

namespace vecto::motion_analysis {
namespace {
using core::CameraSolveOutcome;
constexpr double kMinAngle = 1.;  // median landmark triangulation angle below this: weak baseline, degrees
constexpr double kRotationFit = 1.6; // a rotation-only fit's pair transfer error within 1.6 x a free homography's (mean square)
constexpr double kMinRotation = 1.5; // rotation-only cameras turning less than this cannot calibrate or orient, degrees
constexpr std::uint32_t kMaxUnsolvedPercent = 20; // more of the range's frames unsolved than this: Insufficient
} // namespace

void report_solve(core::CameraSolveResult& result, SolveReport report) {
  auto& solve = result.solve;
  const auto& problem = report.problem;
  const auto& data = report.data;
  const auto& rec = report.rec;
  const auto& consensus = report.consensus;
  const auto& plan = report.plan;
  const auto& lens_decision = report.lens_decision;
  const auto& keyframes = report.keyframes;
  const bool solved = report.solved, trace = report.trace;
  auto& outcome = report.outcome;
  auto& message = report.message;
  const auto fixed = solve_fixed;
  const auto percentile = solve_percentile;
  // 4. Results and diagnostics (spec 11.5).
  result.camera_of_frame.assign(problem.frames, -1);
  result.reference_frame = rec.reference;
  auto& d = solve.diagnostics;
  d.tracks = std::uint32_t(problem.tracks.size());
  d.erratic = std::uint32_t(std::ranges::count(consensus.erratic, true));
  d.parallax = report.parallax;
  d.focal_released = lens_decision.focal_released; d.k1_released = lens_decision.k1_released; d.k2_released = lens_decision.k2_released;
  const auto& spread = lens_decision.uncertainty;
  if (spread.ok && spread.groups) {
    d.focal_sigma = spread.focal; d.k1_sigma = spread.k1; d.k2_sigma = spread.k2; d.focal_k1_correlation = spread.correlation;
    d.uncertainty_groups = spread.groups;
  }
  d.readmitted = lens_decision.readmitted + report.readmitted;
  d.iterations = rec.iterations;
  std::vector<double> errors, angles, coverages;
  // The spatial residual check: inlier shares in the frame's centre and at its edges.
  std::array<std::size_t, 2> band_inliers{}, band_seen{};
  std::array<double, 2> band_squared{};
  const double half_diagonal = .5 * data.diagonal();
  if (solved) {
    for (std::uint32_t f = 0; f < problem.frames; ++f) {
      const auto& pose = rec.poses[f];
      // Never a camera below the registration gate (spec 11.5): such a frame is unsolved, and the Solved
      // Camera holds the nearest solved one there (or passes its own values with Valid off).
      if (!pose.registered || !frame_support(rec, data, f).supported()) continue;
      core::SolvedCamera camera;
      camera.rotation = pose.q;
      const Eigen::Vector3d c = rec.rotation_only ? Eigen::Vector3d::Zero() : pose.center();
      camera.center = {c.x(), c.y(), c.z()};
      double sum{}; std::uint32_t n{};
      std::array<bool, 16> cells{};
      for (const auto o : data.by_frame[f]) {
        const auto& ob = data.observations[o];
        const double radius = std::hypot(ob.raw.x() - rec.lens.cx, ob.raw.y() - rec.lens.cy) / half_diagonal;
        if (!rec.point_valid[ob.track]) continue;
        const bool fits = rec.inlier[o];
        if (radius < 1. / 3 || radius > 2. / 3) {
          // Observations of reconstructed tracks: the gate's share and the inliers' residual per band.
          const std::size_t band = radius > 2. / 3;
          const double e = reprojection_error(rec, data, o);
          ++band_seen[band];
          if (fits && std::isfinite(e)) { ++band_inliers[band]; band_squared[band] += e * e; }
        }
        if (!fits) continue;
        const double e = reprojection_error(rec, data, o);
        if (!std::isfinite(e)) continue;
        sum += e * e; ++n;
        const int x = std::clamp(int(4 * ob.raw.x() / std::max(1u, data.width)), 0, 3), y = std::clamp(int(4 * ob.raw.y() / std::max(1u, data.height)), 0, 3);
        cells[std::size_t(y * 4 + x)] = true;
      }
      camera.observations = n; camera.error = n ? float(std::sqrt(sum / n)) : 0.f;
      camera.coverage = float(std::ranges::count(cells, true)) / 16.f;
      coverages.push_back(camera.coverage);
      result.camera_of_frame[f] = std::int32_t(solve.cameras.size());
      solve.cameras.push_back(camera);
    }
  }
  for (std::uint32_t t = 0; t < problem.tracks.size(); ++t) {
    core::SolvedTrack track;
    track.track = problem.tracks[t].id; track.manual = problem.tracks[t].manual;
    if (consensus.erratic[t]) { track.state = core::SolvedTrackState::erratic; solve.tracks.push_back(std::move(track)); continue; }
    double sum{}, worst{}; std::uint32_t inliers{};
    for (const auto o : data.by_track[t]) {
      const auto& ob = data.observations[o];
      const auto camera = result.camera_of_frame[ob.frame];
      if (camera < 0 || !rec.point_valid[t]) continue;
      const double e = reprojection_error(rec, data, o);
      if (!std::isfinite(e)) continue;
      const bool inlier = rec.inlier[o];
      track.observations.push_back({std::uint32_t(camera), float(e), {float(ob.raw.x()), float(ob.raw.y())}, inlier});
      if (inlier) { sum += e * e; worst = std::max(worst, e); ++inliers; errors.push_back(e); }
      ++d.observations;
    }
    d.inliers += inliers;
    if (solved && rec.point_valid[t] && inliers >= 2) {
      track.state = rec.rotation_only ? core::SolvedTrackState::direction : core::SolvedTrackState::landmark;
      track.position = {rec.points[t].x(), rec.points[t].y(), rec.points[t].z()};
      track.error = float(std::sqrt(sum / inliers)); track.max_error = float(worst);
      if (!rec.rotation_only) angles.push_back(triangulation_angle(rec, data, t));
      ++d.landmarks;
    } else if (!data.by_track[t].empty()) {
      track.state = core::SolvedTrackState::rejected; track.observations.clear(); ++d.rejected;
    }
    solve.tracks.push_back(std::move(track));
  }
  d.solved_frames = std::uint32_t(solve.cameras.size());
  if (!errors.empty()) {
    double sq{}; for (const double e : errors) sq += e * e;
    d.rms = std::sqrt(sq / double(errors.size())); d.median = percentile(errors, .5); d.p95 = percentile(errors, .95);
  }
  if (!coverages.empty()) {
    d.coverage_mean = std::accumulate(coverages.begin(), coverages.end(), 0.) / double(coverages.size());
    d.coverage_min = *std::ranges::min_element(coverages);
  }
  d.angle_median = percentile(angles, .5); d.angle_p10 = percentile(angles, .1);
  for (std::size_t band = 0; band < 2; ++band) {
    if (band_seen[band] < 50 || !band_inliers[band]) continue;
    (band ? d.edge_inliers : d.centre_inliers) = double(band_inliers[band]) / double(band_seen[band]);
    (band ? d.edge_rms : d.centre_rms) = std::sqrt(band_squared[band] / double(band_inliers[band]));
  }
  if (trace && solved) {
    std::array<std::size_t, 3> edge{};  // edge-band observations: no landmark, rejected, rejected but within 4 px now
    for (std::uint32_t o = 0; o < data.observations.size(); ++o) {
      const auto& ob = data.observations[o];
      if (!rec.poses[ob.frame].registered || std::hypot(ob.raw.x() - rec.lens.cx, ob.raw.y() - rec.lens.cy) / half_diagonal <= 2. / 3) continue;
      if (!rec.point_valid[ob.track]) ++edge[0];
      else if (!rec.inlier[o]) { ++edge[1]; edge[2] += reprojection_error(rec, data, o) <= kInlierPx; }
    }
    std::fprintf(stderr, "camera solve edges: %zu observations, %zu inliers, %zu without a landmark, %zu rejected (%zu within the gate now)\n",
                 band_seen[1], band_inliers[1], edge[0], edge[1], edge[2]);
  }
  solve.lens = rec.lens.tracking();
  solve.lens_supplied = plan.known;
  // 5. The honest outcome (spec 11.5).
  std::uint32_t observed_frames{};
  for (std::uint32_t f = 0; f < data.frames; ++f) observed_frames += data.by_frame[f].size() >= 6;
  const double gate = std::max(2., .001 * data.diagonal());
  const std::string spread_text = d.uncertainty_groups ? "focal ±" + fixed(d.focal_sigma, 0) + " px" +
      (d.k1_released || lens_decision.coupled ? ", k1 ±" + fixed(d.k1_sigma, 3) : std::string{}) + " over " +
      std::to_string(d.uncertainty_groups) + " track blocks" : std::string("its uncertainty could not be estimated");
  // Frame edges fitting much worse than the centre: an unmodelled (or under-modelled) distortion.
  const bool edges_worse = d.edge_inliers >= 0 && d.centre_inliers > 0 &&
      (d.edge_inliers < .9 * d.centre_inliers || d.edge_rms > 1.5 * d.centre_rms + .1);
  const std::string edge_note = edges_worse ? "frame-edge observations fit worse than the centre (RMS " + fixed(d.edge_rms, 2) + " vs " +
      fixed(d.centre_rms, 2) + " px, " + fixed(100 * d.edge_inliers, 0) + "% vs " + fixed(100 * d.centre_inliers, 0) +
      "% within the gate): the lens is likely distorted" : std::string{};
  const auto notes = [&] {
    std::vector<std::string> parts;
    if (!plan.known && !lens_decision.focal_released) parts.emplace_back(plan.prior ? "focal held at the metadata prior (not observable)" : "focal not determined");
    if (!plan.known && !plan.distortion) parts.emplace_back("lens distortion not modelled (Estimate Distortion off)");
    else if (!plan.known && !lens_decision.k1_released) parts.emplace_back("k1 locked at 0 (distortion not supported by the tracks)");
    if (!edge_note.empty() && !plan.known) parts.push_back(edge_note);
    std::string text;
    for (const auto& part : parts) text += (text.empty() ? "" : "; ") + part;
    return text;
  };
  // Unsolved frames (no published camera): too many of them, or a stretch inside the solved range, break the
  // camera path (the Solved Camera would hold one pose across it and then jump): Insufficient.
  std::uint32_t interior{}, run{};
  {
    std::int64_t first = -1, last = -1;
    for (std::uint32_t f = 0; f < problem.frames; ++f) if (result.camera_of_frame[f] >= 0) { if (first < 0) first = f; last = f; }
    for (std::int64_t f = first; f >= 0 && f <= last; ++f) {
      if (result.camera_of_frame[std::size_t(f)] < 0) { interior = std::max(interior, ++run); continue; }
      run = 0;
    }
  }
  const std::uint32_t unsolved = problem.frames - d.solved_frames;
  if (outcome == CameraSolveOutcome::camera_and_depth && solved) {
    if (d.solved_frames < std::max(8u, observed_frames / 2) || d.landmarks < 20) {
      outcome = CameraSolveOutcome::insufficient;
      message = "only " + std::to_string(d.solved_frames) + " of " + std::to_string(observed_frames) + " frames could be registered";
    } else if (rec.rotation_only) {
      const double span = rotation_span(rec);
      if (span < kMinRotation) { outcome = CameraSolveOutcome::insufficient; message = "the camera barely moves (" + fixed(span, 1) + "° rotation, no parallax)"; }
      // A rotation explains consecutive keyframes about as well as free homographies do; a camera
      // translating in front of a near-planar scene fits homographies but leaves a rotation worse.
      else if (const double ratio = rotation_fit_ratio(rec, data, keyframes); d.rms > gate || ratio > kRotationFit) {
        outcome = CameraSolveOutcome::ambiguous;
        message = "a rotation-only camera does not explain the tracks (" + fixed(ratio, 2) + "x the free homography error, RMS " +
            fixed(d.rms, 2) + " px): the camera translates, but a near-planar scene or too little parallax supports no depth";
      }
      else if (lens_decision.coupled && !plan.prior) {
        outcome = CameraSolveOutcome::ambiguous;
        message = "focal length and lens distortion cannot be separated in this rotation (" + spread_text + "); supply a known lens";
      } else if (!lens_decision.focal_observable && !plan.prior) {
        outcome = CameraSolveOutcome::ambiguous;
        message = "the focal length is not determined by this rotation (" + spread_text + "); supply a known lens";
      } else {
        outcome = CameraSolveOutcome::rotation_only;
        message = solve.settings.mode == core::CameraSolveMode::rotation_only ? "rotation-only solve requested" :
            "no frame pair shows enough parallax for depth (median " + fixed(d.parallax, 2) + "°)";
        if (const auto extra = notes(); !extra.empty()) message += "; " + extra;
      }
    } else if (d.rms > gate) {
      outcome = CameraSolveOutcome::ambiguous; message = "residuals too high (RMS " + fixed(d.rms, 2) + " px)";
    } else if (d.angle_median < kMinAngle) {
      outcome = CameraSolveOutcome::ambiguous; message = "weak baseline: median triangulation angle " + fixed(d.angle_median, 2) + "°";
    } else if (lens_decision.coupled && !plan.prior && !plan.known) {
      outcome = CameraSolveOutcome::ambiguous;
      message = "focal length and lens distortion cannot be separated (" + spread_text +
          "): neither is determined; supply a known lens, or solve a range where the camera turns more";
    } else if (!lens_decision.focal_observable && !plan.prior && !plan.known) {
      outcome = CameraSolveOutcome::ambiguous;
      message = "the focal length is not determined (" + spread_text + ", over 5 %); supply a known lens";
    } else {
      message = notes();
    }
  }
  if (solved && camera_solve_published(outcome)) {
    // A result that would publish cameras: too many unsolved frames, or a stretch of them inside the range.
    if (100 * std::uint64_t(unsolved) > kMaxUnsolvedPercent * std::uint64_t(problem.frames)) {
      outcome = CameraSolveOutcome::insufficient;
      message = std::to_string(unsolved) + " of " + std::to_string(problem.frames) + " frames could not be registered (more than " +
          std::to_string(kMaxUnsolvedPercent) + " %): the camera path is incomplete";
    } else if (interior > core::camera_solve_max_gap(problem.frames)) {
      outcome = CameraSolveOutcome::insufficient;
      message = std::to_string(interior) + " consecutive frames inside the solved range could not be registered: the camera path breaks there";
    }
  }
  if (!solved && outcome == CameraSolveOutcome::camera_and_depth) outcome = CameraSolveOutcome::insufficient;
  solve.outcome = outcome;
  solve.message = message;
  solve.message = message;
  // spec 12.4: rolling shutter / in-camera stabilization (a warning attached to the result).
  if (solved && camera_solve_published(outcome)) check_shutter(result, rec, data);
}
} // namespace vecto::motion_analysis
