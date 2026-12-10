#include "camera_solve_chunks.hpp"

#include "camera_bundle.hpp"

#include <Eigen/Dense>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <random>
#include <vector>

namespace vecto::motion_analysis {
namespace {
// A chunk needs this many keyframes of its own, and is reconstructed with up to this many registered
// keyframes on each side, which it then shares with the main reconstruction (cameras to join on).
constexpr std::size_t kMinChunkKeyframes = 3;
constexpr std::size_t kSharedKeyframes = 4;
// Joining: the landmarks (and camera centres) both reconstructions hold, a robust similarity over them.
constexpr std::size_t kMinJoinPoints = 8;
constexpr double kJoinInlierShare = .5;
constexpr double kJoinTolerance = .05;  // of the main reconstruction's median spread of those points
constexpr int kJoinTrials = 256;
constexpr std::size_t kMaxChunks = 12;
// Joining on shared cameras: their rotations must agree within this (radians), and their centres land
// within this share of the widest distance between them.
constexpr double kJoinMaxTurn = 2. / 57.29577951308232;
constexpr double kJoinCameraTolerance = .15;

struct Similarity final {
  double scale{1};
  Eigen::Matrix3d rotation = Eigen::Matrix3d::Identity();
  Eigen::Vector3d shift = Eigen::Vector3d::Zero();
  [[nodiscard]] Eigen::Vector3d apply(const Eigen::Vector3d& x) const { return scale * rotation * x + shift; }
};

// Least-squares similarity mapping `from` onto `to` (Umeyama), over the indexed pairs.
std::optional<Similarity> umeyama(const std::vector<Eigen::Vector3d>& from, const std::vector<Eigen::Vector3d>& to,
                                  const std::vector<std::size_t>& use) {
  if (use.size() < 3) return std::nullopt;
  Eigen::Vector3d mean_from = Eigen::Vector3d::Zero(), mean_to = Eigen::Vector3d::Zero();
  for (const auto i : use) {
    mean_from += from[i];
    mean_to += to[i];
  }
  mean_from /= double(use.size());
  mean_to /= double(use.size());
  Eigen::Matrix3d covariance = Eigen::Matrix3d::Zero();
  double variance{};
  for (const auto i : use) {
    const Eigen::Vector3d a = from[i] - mean_from, b = to[i] - mean_to;
    covariance += b * a.transpose();
    variance += a.squaredNorm();
  }
  covariance /= double(use.size());
  variance /= double(use.size());
  if (!(variance > 0)) return std::nullopt;
  const Eigen::JacobiSVD<Eigen::Matrix3d> svd(covariance, Eigen::ComputeFullU | Eigen::ComputeFullV);
  Eigen::Matrix3d sign = Eigen::Matrix3d::Identity();
  if (svd.matrixU().determinant() * svd.matrixV().determinant() < 0) sign(2, 2) = -1;
  Similarity result;
  result.rotation = svd.matrixU() * sign * svd.matrixV().transpose();
  result.scale = (svd.singularValues().asDiagonal() * sign).trace() / variance;
  result.shift = mean_to - result.scale * result.rotation * mean_from;
  if (!(result.scale > 0) || !std::isfinite(result.scale)) return std::nullopt;
  return result;
}

// RANSAC over 3-point samples, then the fit over the inliers. None when too few agree.
std::optional<Similarity> robust_similarity(const std::vector<Eigen::Vector3d>& from, const std::vector<Eigen::Vector3d>& to,
                                            std::size_t& inliers) {
  inliers = 0;
  if (from.size() < kMinJoinPoints) return std::nullopt;
  Eigen::Vector3d centre = Eigen::Vector3d::Zero();
  for (const auto& y : to) centre += y;
  centre /= double(to.size());
  std::vector<double> spread;
  for (const auto& y : to) spread.push_back((y - centre).norm());
  std::nth_element(spread.begin(), spread.begin() + std::ptrdiff_t(spread.size() / 2), spread.end());
  const double tolerance = kJoinTolerance * std::max(spread[spread.size() / 2], 1e-9);
  const auto agreeing = [&](const Similarity& s) {
    std::vector<std::size_t> found;
    for (std::size_t i = 0; i < from.size(); ++i) {
      if ((s.apply(from[i]) - to[i]).norm() <= tolerance) found.push_back(i);
    }
    return found;
  };
  std::mt19937 random(7);
  std::uniform_int_distribution<std::size_t> pick(0, from.size() - 1);
  std::vector<std::size_t> best;
  for (int trial = 0; trial < kJoinTrials; ++trial) {
    const std::vector<std::size_t> sample{pick(random), pick(random), pick(random)};
    if (sample[0] == sample[1] || sample[1] == sample[2] || sample[0] == sample[2]) continue;
    const auto s = umeyama(from, to, sample);
    if (!s) continue;
    auto found = agreeing(*s);
    if (found.size() > best.size()) best = std::move(found);
  }
  if (best.size() < kMinJoinPoints || double(best.size()) < kJoinInlierShare * double(from.size())) return std::nullopt;
  auto fitted = umeyama(from, to, best);
  if (!fitted) return std::nullopt;
  inliers = agreeing(*fitted).size();
  return fitted;
}

// The similarity from cameras both reconstructions registered (the chunk's shared keyframes): rotation
// from their orientations, scale from the distances between their centres, shift from the centres.
// Across a view change (the dune's ridge) the two sides share cameras but hardly any landmark. None
// with fewer than two shared cameras, too short a baseline, or cameras that disagree.
std::optional<Similarity> camera_similarity(const Reconstruction& rec, const Reconstruction& chunk,
                                            const std::vector<std::uint32_t>& shared, bool trace) {
  if (shared.size() < 2) return std::nullopt;
  // Rotation (chunk world -> main world) per camera: R_main^T R_chunk; their chordal mean.
  Eigen::Matrix3d sum = Eigen::Matrix3d::Zero();
  std::vector<Eigen::Matrix3d> turns;
  for (const auto k : shared) {
    turns.push_back(rec.poses[k].rotation().transpose() * chunk.poses[k].rotation());
    sum += turns.back();
  }
  const Eigen::JacobiSVD<Eigen::Matrix3d> svd(sum, Eigen::ComputeFullU | Eigen::ComputeFullV);
  Eigen::Matrix3d sign = Eigen::Matrix3d::Identity();
  if (svd.matrixU().determinant() * svd.matrixV().determinant() < 0) sign(2, 2) = -1;
  Similarity result;
  result.rotation = svd.matrixU() * sign * svd.matrixV().transpose();
  for (const auto& turn : turns) {
    const double cosine = std::clamp(((result.rotation.transpose() * turn).trace() - 1) / 2, -1., 1.);
    if (std::acos(cosine) > kJoinMaxTurn) {
      if (trace) {
        std::fprintf(stderr, "camera solve chunk join: shared cameras turn %.2f deg apart\n", std::acos(cosine) * 57.29577951308232);
      }
      return std::nullopt;
    }
  }
  // Scale: the median ratio of the centres' distances, over pairs with a usable baseline.
  std::vector<double> ratios;
  double widest{};
  for (std::size_t i = 0; i < shared.size(); ++i) {
    for (std::size_t j = i + 1; j < shared.size(); ++j) {
      const double main = (rec.poses[shared[i]].center() - rec.poses[shared[j]].center()).norm();
      const double own = (chunk.poses[shared[i]].center() - chunk.poses[shared[j]].center()).norm();
      widest = std::max(widest, main);
      if (own > 1e-9 && main > 1e-9) ratios.push_back(main / own);
    }
  }
  if (ratios.empty() || !(widest > 0)) return std::nullopt;
  std::nth_element(ratios.begin(), ratios.begin() + std::ptrdiff_t(ratios.size() / 2), ratios.end());
  result.scale = ratios[ratios.size() / 2];
  Eigen::Vector3d shift = Eigen::Vector3d::Zero();
  for (const auto k : shared) shift += rec.poses[k].center() - result.scale * result.rotation * chunk.poses[k].center();
  result.shift = shift / double(shared.size());
  // The shared centres must land where the main reconstruction has them.
  for (const auto k : shared) {
    const double off = (result.apply(chunk.poses[k].center()) - rec.poses[k].center()).norm();
    if (off > kJoinCameraTolerance * widest) {
      if (trace) std::fprintf(stderr, "camera solve chunk join: camera %u lands %.3f of the baseline away\n", k, off / widest);
      return std::nullopt;
    }
  }
  return result;
}

// Every registered keyframe (and its observations' landmarks) adjusted together.
void adjust_all(Reconstruction& rec, const SolveData& data, const std::vector<std::uint32_t>& keyframes,
                const GrowOptions& options, std::stop_token stop) {
  BundleOptions all;
  for (const auto k : keyframes) {
    if (rec.poses[k].registered) all.frames.push_back(k);
  }
  all.focal = options.focal;
  all.k1 = options.k1;
  all.k2 = options.k2;
  all.focal_prior = options.focal_prior;
  all.focal_prior_sigma = options.focal_prior_sigma;
  all.iterations = 40;
  (void)bundle_adjust(rec, data, all, stop);
  (void)reject_outliers(rec, data, kInlierPx);
}
}  // namespace

ChunkReport extend_with_chunks(Reconstruction& rec, const SolveData& data, const std::vector<std::uint32_t>& keyframes,
                               const GrowOptions& options, std::stop_token stop, bool trace) {
  ChunkReport report;
  if (rec.rotation_only) return report;
  std::vector<bool> tried(keyframes.size(), false);
  while (!stop.stop_requested() && report.chunks < kMaxChunks) {
    // The first untried run of consecutive unregistered keyframes long enough to start from.
    std::size_t begin = keyframes.size(), end = keyframes.size();
    for (std::size_t i = 0; i < keyframes.size();) {
      if (rec.poses[keyframes[i]].registered || tried[i]) {
        ++i;
        continue;
      }
      std::size_t j = i;
      while (j < keyframes.size() && !rec.poses[keyframes[j]].registered) ++j;
      if (j - i >= kMinChunkKeyframes) {
        begin = i;
        end = j;
        break;
      }
      for (std::size_t k = i; k < j; ++k) tried[k] = true;
      i = j;
    }
    if (begin == keyframes.size()) break;
    for (std::size_t k = begin; k < end; ++k) tried[k] = true;

    // The chunk: its own keyframes plus registered neighbours on each side, shared with `rec`.
    std::vector<std::uint32_t> subset;
    const std::size_t first = begin >= kSharedKeyframes ? begin - kSharedKeyframes : 0;
    const std::size_t last = std::min(keyframes.size(), end + kSharedKeyframes);
    for (std::size_t k = first; k < last; ++k) subset.push_back(keyframes[k]);
    const auto diagnosis = diagnose(data, rec.lens, subset, stop);
    if (!diagnosis.init) {
      if (trace) std::fprintf(stderr, "camera solve chunk %u-%u: no initial pair\n", subset.front(), subset.back());
      continue;
    }
    Reconstruction chunk;
    chunk.lens = rec.lens;
    GrowOptions fixed;  // the main reconstruction's lens, unchanged
    if (!reconstruct_keyframes(chunk, data, subset, *diagnosis.init, fixed, stop)) {
      if (trace) std::fprintf(stderr, "camera solve chunk %u-%u: did not reconstruct\n", subset.front(), subset.back());
      continue;
    }
    ++report.chunks;

    // Join on the landmarks and camera centres both hold.
    std::vector<Eigen::Vector3d> from, to;
    for (std::size_t track = 0; track < rec.points.size(); ++track) {
      if (rec.point_valid[track] && chunk.point_valid[track]) {
        from.push_back(chunk.points[track]);
        to.push_back(rec.points[track]);
      }
    }
    for (const auto k : subset) {
      if (rec.poses[k].registered && chunk.poses[k].registered) {
        from.push_back(chunk.poses[k].center());
        to.push_back(rec.poses[k].center());
      }
    }
    std::size_t inliers{};
    auto similarity = robust_similarity(from, to, inliers);
    std::vector<std::uint32_t> shared;
    for (const auto k : subset) {
      if (rec.poses[k].registered && chunk.poses[k].registered) shared.push_back(k);
    }
    const bool on_cameras = !similarity;
    if (!similarity) similarity = camera_similarity(rec, chunk, shared, trace);
    if (trace) {
      std::fprintf(stderr, "camera solve chunk %u-%u: %zu shared points (%zu agree), %zu shared cameras%s\n", subset.front(),
                   subset.back(), from.size(), inliers, shared.size(),
                   !similarity ? " (not joined)" : on_cameras ? " (joined on the cameras)" : " (joined on the points)");
    }
    if (!similarity) continue;

    // Bring the chunk's new cameras and landmarks into the main reconstruction's frame.
    const Eigen::Matrix3d turn = similarity->rotation.transpose();
    for (const auto k : subset) {
      if (rec.poses[k].registered || !chunk.poses[k].registered) continue;
      const Eigen::Matrix3d rotation = chunk.poses[k].rotation() * turn;
      const Eigen::Vector3d translation = similarity->scale * chunk.poses[k].translation() - rotation * similarity->shift;
      rec.poses[k].set(rotation, translation);
      rec.poses[k].registered = true;
      for (const auto o : data.by_frame[k]) rec.inlier[o] = chunk.inlier[o];
      ++report.keyframes;
    }
    for (std::size_t track = 0; track < rec.points.size(); ++track) {
      if (!rec.point_valid[track] && chunk.point_valid[track]) {
        rec.points[track] = similarity->apply(chunk.points[track]);
        rec.point_valid[track] = true;
      }
    }
    ++report.joined;
    // Frames between keyframes register against the joined landmarks later (register_frames).
    adjust_all(rec, data, keyframes, options, stop);
  }
  return report;
}
}  // namespace vecto::motion_analysis
