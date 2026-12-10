// Rolling shutter / in-camera stabilization detection (TRACK-003 T3a-2; spec 12.4).
#include "camera_solve_shutter.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace vecto::motion_analysis {
namespace {
constexpr std::uint32_t kBlocks = 8;      // jackknife time blocks
constexpr std::uint32_t kWindow = 30;     // frames per local window of the affected range
struct Sample final { std::uint32_t frame{}; Eigen::Vector2d residual, velocity, position; std::uint32_t track{}; };
// Least-squares readout over the samples in [first, last) by frame and its explained share of the
// residual variance, for one axis (0: columns, 1: rows). (Review m8 suggested the velocity itself as a
// nuisance regressor against a lagging tracker; measured, a tracker lag is absorbed by the camera poses
// when uniform, and when it varies per feature the nuisance term only shrinks the row term's
// information on unevenly placed features: a per-feature lag of 0-0.6 frame read 0.111 +- 0.026 frame
// with it, 0.013 +- 0.007 without. Not adopted; the share gate holds either way.)
struct Fit final { double readout{}, share{}, weight{}; };
Fit fit(const std::vector<Sample>& samples, const SolveData& data, int axis, std::uint32_t first, std::uint32_t last, std::uint32_t skip_first = 1,
        std::uint32_t skip_last = 0) {
  double rw{}, ww{}, rr{};
  const double size = axis ? double(data.height) : double(data.width);
  for (const auto& s : samples) {
    if (s.frame < first || s.frame >= last || (s.frame >= skip_first && s.frame < skip_last)) continue;
    const Eigen::Vector2d w = s.velocity * (s.position[axis] / size - .5);
    rw += s.residual.dot(w); ww += w.squaredNorm(); rr += s.residual.squaredNorm();
  }
  if (ww <= 0 || rr <= 0) return {};
  // A row read later sees the feature further along its motion: residual = readout * w (positive:
  // the top row first).
  return {rw / ww, rw * rw / ww / rr, ww};
}
} // namespace

void check_shutter(core::CameraSolveResult& result, const Reconstruction& rec, const SolveData& data) {
  auto& d = result.solve.diagnostics;
  std::vector<Sample> samples;
  std::vector<double> speeds;
  for (std::uint32_t o = 0; o < data.observations.size(); ++o) {
    const auto& ob = data.observations[o];
    if (!rec.inlier[o] || !rec.point_valid[ob.track] || !rec.poses[ob.frame].registered) continue;
    const auto projected = project(rec, ob.frame, rec.points[ob.track]);
    if (!projected) continue;
    const auto before = ob.frame ? data.find(ob.track, ob.frame - 1) : std::nullopt;
    const auto after = data.find(ob.track, ob.frame + 1);
    // Central differences only: a one-sided difference at a track's end contains this observation's
    // own error, which would correlate with its residual (m8).
    if (!before || !after) continue;
    const Eigen::Vector2d velocity = .5 * (data.observations[*after].raw - data.observations[*before].raw);
    samples.push_back({ob.frame, ob.raw - *projected, velocity, ob.raw, ob.track});
    speeds.push_back(velocity.norm());
  }
  if (samples.size() < 200) return;
  // A steady image motion shears every frame alike, which the reconstruction absorbs as scene
  // geometry; what remains follows each track's velocity change from its own mean.
  std::vector<Eigen::Vector2d> mean(data.by_track.size(), Eigen::Vector2d::Zero());
  std::vector<double> samples_of(data.by_track.size(), 0);
  for (const auto& s : samples) { mean[s.track] += s.velocity; ++samples_of[s.track]; }
  for (auto& s : samples) s.velocity -= mean[s.track] / samples_of[s.track];
  // 1. Rolling shutter: the axis whose readout explains more of the residual.
  std::array<Fit, 2> global{fit(samples, data, 0, 0, data.frames), fit(samples, data, 1, 0, data.frames)};
  const int axis = global[1].share >= global[0].share ? 1 : 0;
  const auto& best = global[std::size_t(axis)];
  // Time blocks of equal frame spans over the frames holding samples.
  std::uint32_t lo = data.frames, hi = 0;
  for (const auto& s : samples) { lo = std::min(lo, s.frame); hi = std::max(hi, s.frame); }
  std::vector<double> replicates;
  const double span = double(hi + 1 - lo) / kBlocks;
  for (std::uint32_t g = 0; g < kBlocks; ++g) {
    const auto a = lo + std::uint32_t(std::floor(g * span)), b = lo + std::uint32_t(std::floor((g + 1) * span));
    const auto replicate = fit(samples, data, axis, 0, data.frames, a, b);
    if (replicate.weight > 0) replicates.push_back(replicate.readout);
  }
  double sigma{};
  if (replicates.size() >= 4) {
    double replicate_mean{}; for (const double r : replicates) replicate_mean += r; replicate_mean /= double(replicates.size());
    for (const double r : replicates) sigma += (r - replicate_mean) * (r - replicate_mean);
    sigma = std::sqrt(sigma * double(replicates.size() - 1) / double(replicates.size()));
  }
  std::ranges::nth_element(speeds, speeds.begin() + std::ptrdiff_t(speeds.size() / 2));
  const bool moving = speeds[speeds.size() / 2] >= 1;  // px/frame: a still camera shows no readout
  d.readout = best.readout; d.readout_share = best.share; d.readout_sigma = sigma; d.readout_axis = std::uint8_t(axis);
  const bool shutter = moving && sigma > 0 && std::abs(best.readout) >= kReadoutMin && std::abs(best.readout) >= kReadoutSignificance * sigma &&
      best.share >= kReadoutShare;
  // 2. Per-frame radial scale and its jumps between consecutive frames.
  std::vector<double> scale(data.frames, 0), noise(data.frames, 0), weight(data.frames, 0);
  double residual_variance{}; std::size_t count{};
  const Eigen::Vector2d centre(rec.lens.cx, rec.lens.cy);
  for (const auto& s : samples) {
    const Eigen::Vector2d radial = s.position - centre;
    scale[s.frame] += s.residual.dot(radial); weight[s.frame] += radial.squaredNorm();
    residual_variance += s.residual.squaredNorm(); count += 2;
  }
  residual_variance /= double(std::max<std::size_t>(1, count));
  for (std::uint32_t f = 0; f < data.frames; ++f)
    if (weight[f] > 0) { scale[f] /= weight[f]; noise[f] = residual_variance / weight[f]; }
  std::vector<double> z2;
  std::vector<std::uint32_t> jumps;
  for (std::uint32_t f = 1; f + 1 < data.frames; ++f) {
    if (weight[f - 1] <= 0 || weight[f] <= 0 || weight[f + 1] <= 0) continue;
    const double jump = scale[f] - .5 * (scale[f - 1] + scale[f + 1]);
    const double variance = noise[f] + .25 * (noise[f - 1] + noise[f + 1]);
    if (!(variance > 0.0)) continue;
    const double z = jump * jump / variance;
    z2.push_back(z);
    if (z >= kScaleJitter * kScaleJitter) jumps.push_back(f);
  }
  if (z2.size() >= 20) {
    std::ranges::nth_element(z2, z2.begin() + std::ptrdiff_t(z2.size() / 2));
    d.scale_jitter = std::sqrt(z2[z2.size() / 2] / .455);  // the median of chi-square(1) is 0.455
  }
  const bool jitter = d.scale_jitter >= kScaleJitter;
  d.suspected = shutter || jitter;
  if (!d.suspected) return;
  // The affected range: windows whose own readout keeps the sign and at least half the strength
  // (rolling shutter), else the frames whose scale jumps (stabilization).
  std::int64_t first = -1, last = -1;
  const auto take = [&](std::uint32_t a, std::uint32_t b) {
    if (first < 0 || a < first) first = a;
    if (b > last) last = b;
  };
  if (shutter) {
    for (std::uint32_t a = lo; a <= hi; a += kWindow / 2) {
      const auto b = std::min(hi + 1, a + kWindow);
      const auto local = fit(samples, data, axis, a, b);
      if (local.weight > 0 && local.readout * best.readout > 0 && std::abs(local.readout) >= .5 * std::abs(best.readout) &&
          local.share >= .5 * best.share)
        take(a, b - 1);
      if (b > hi) break;
    }
  }
  for (const auto f : jumps) if (jitter) take(f, f);
  if (first < 0) { first = lo; last = hi; }
  // Frames to cameras (the nearest solved frame inside the range).
  const auto camera = [&](std::int64_t f, int direction) {
    for (; f >= 0 && f < std::int64_t(result.camera_of_frame.size()); f += direction)
      if (result.camera_of_frame[std::size_t(f)] >= 0) return result.camera_of_frame[std::size_t(f)];
    return std::int32_t(-1);
  };
  d.suspect_first = camera(first, 1); d.suspect_last = camera(last, -1);
}
} // namespace vecto::motion_analysis
