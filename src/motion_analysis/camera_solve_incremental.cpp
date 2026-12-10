#include "camera_solve_incremental.hpp"
#include "vecto/core/work_pool.hpp"
#include "vecto/platform/environment.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <string>

namespace vecto::motion_analysis {
namespace {
double median_of(std::vector<double> v) {
  if (v.empty()) return 0;
  const auto mid = v.begin() + std::ptrdiff_t(v.size() / 2);
  std::nth_element(v.begin(), mid, v.end());
  return *mid;
}
// Tracks seen on both frames with their raw positions there.
struct Shared final { std::vector<std::uint32_t> tracks; std::vector<Eigen::Vector2d> a, b; };
Shared shared_tracks(const SolveData& data, std::uint32_t fa, std::uint32_t fb) {
  Shared s;
  for (const auto o : data.by_frame[fa]) {
    const auto& ob = data.observations[o];
    if (const auto other = data.find(ob.track, fb)) {
      s.tracks.push_back(ob.track); s.a.push_back(ob.raw); s.b.push_back(data.observations[*other].raw);
    }
  }
  return s;
}
// Share of a 4 x 4 image grid holding the points.
double coverage(const SolveData& data, const std::vector<Eigen::Vector2d>& raw) {
  std::array<bool, 16> cells{};
  for (const auto& p : raw) {
    const int x = std::clamp(int(4 * p.x() / std::max(1u, data.width)), 0, 3), y = std::clamp(int(4 * p.y() / std::max(1u, data.height)), 0, 3);
    cells[std::size_t(y * 4 + x)] = true;
  }
  return double(std::ranges::count(cells, true)) / 16.;
}
// A track's landmark from its registered inlier observations, checked: in front of every observing
// camera, within the reprojection gate on at least two, with the required triangulation angle.
bool triangulate_track(Reconstruction& rec, const SolveData& data, std::uint32_t track, double min_angle) {
  std::vector<const SolvePose*> poses;
  std::vector<Eigen::Vector2d> normalised;
  std::vector<std::uint32_t> used;
  for (const auto o : data.by_track[track]) {
    const auto& ob = data.observations[o];
    if (!rec.inlier[o] || !rec.poses[ob.frame].registered) continue;
    poses.push_back(&rec.poses[ob.frame]); normalised.push_back(rec.lens.normalise(ob.raw)); used.push_back(o);
  }
  if (poses.size() < 2) return false;
  const auto point = triangulate(poses, normalised);
  if (!point) return false;
  rec.points[track] = *point; rec.point_valid[track] = true;
  std::size_t good{};
  for (const auto o : used) {
    const double e = reprojection_error(rec, data, o);
    if (!std::isfinite(e)) { rec.point_valid[track] = false; return false; } // behind a camera
    good += e <= kInlierPx;
  }
  if (good < 2 || triangulation_angle(rec, data, track) < min_angle) { rec.point_valid[track] = false; return false; }
  return true;
}
std::size_t correspondences(const Reconstruction& rec, const SolveData& data, std::uint32_t frame) {
  std::size_t n{};
  for (const auto o : data.by_frame[frame]) n += rec.point_valid[data.observations[o].track] && rec.inlier[o];
  return n;
}
// reject_outliers over the observations on `frames` only (the windowed growth's free frames): landmarks of
// the tracks touched are invalidated when left with fewer than two inliers or behind a camera.
void reject_frame_outliers(Reconstruction& rec, const SolveData& data, const std::vector<std::uint32_t>& frames, double gate_px) {
  std::vector<std::uint32_t> touched;
  for (const auto f : frames) {
    for (const auto o : data.by_frame[f]) {
      const auto track = data.observations[o].track;
      if (!rec.point_valid[track] || !rec.inlier[o]) continue;
      const double e = reprojection_error(rec, data, o);
      if (std::isfinite(e) && e <= gate_px) continue;
      if (std::isfinite(e)) rec.inlier[o] = false;
      touched.push_back(track);
    }
  }
  std::ranges::sort(touched);
  touched.erase(std::unique(touched.begin(), touched.end()), touched.end());
  for (const auto track : touched) {
    std::size_t inliers{};
    bool behind = false;
    for (const auto o : data.by_track[track]) {
      if (!rec.inlier[o] || !rec.poses[data.observations[o].frame].registered) continue;
      const double e = reprojection_error(rec, data, o);
      if (!std::isfinite(e)) behind = true;
      else inliers += e <= gate_px;
    }
    if (inliers < 2 || behind) rec.point_valid[track] = false;
  }
}
// Why the tracks of `frame` have no landmark (VECTO_CAMERA_SOLVE_TRACE, where growth stops): seen on fewer
// than two registered frames, or triangulated below the angle, behind a camera or outside the gate.
void trace_unreconstructed(const Reconstruction& rec, const SolveData& data, std::uint32_t frame) {
  std::size_t landmarks{}, unseen{}, narrow{}, failed{};
  std::vector<double> angles;
  for (const auto o : data.by_frame[frame]) {
    const auto track = data.observations[o].track;
    if (rec.point_valid[track]) { ++landmarks; continue; }
    std::vector<const SolvePose*> poses;
    std::vector<Eigen::Vector2d> normalised;
    for (const auto p : data.by_track[track]) {
      const auto& ob = data.observations[p];
      if (!rec.inlier[p] || !rec.poses[ob.frame].registered) continue;
      poses.push_back(&rec.poses[ob.frame]); normalised.push_back(rec.lens.normalise(ob.raw));
    }
    if (poses.size() < 2) { ++unseen; continue; }
    double widest{};  // the widest angle between the track's world rays (rotation-compensated)
    for (std::size_t i = 0; i < poses.size(); ++i) {
      const Eigen::Vector3d a = poses[i]->rotation().transpose() * Eigen::Vector3d(normalised[i].x(), normalised[i].y(), 1).normalized();
      for (std::size_t j = i + 1; j < poses.size(); ++j) {
        const Eigen::Vector3d b = poses[j]->rotation().transpose() * Eigen::Vector3d(normalised[j].x(), normalised[j].y(), 1).normalized();
        widest = std::max(widest, std::acos(std::clamp(a.dot(b), -1., 1.)) * kDegrees);
      }
    }
    angles.push_back(widest);
    if (widest < kTriangulationAngle) ++narrow;
    else ++failed;
  }
  std::fprintf(stderr, "camera solve frame %u tracks: %zu landmarks, %zu on fewer than 2 registered frames, %zu below %.1f deg "
               "(median ray angle %.2f deg), %zu wide enough but rejected\n", frame, landmarks, unseen, narrow, kTriangulationAngle,
               median_of(angles), failed);
}
// PnP then a robust pose adjustment; the pose stays unregistered unless enough inliers agree.
// One VECTO_CAMERA_SOLVE_TRACE line per registration attempt: PnP inliers of its candidates, the
// landmarks the frame sees (all / inlier observations), the pose fit's support, the verdict and the
// focal length at that moment.
void trace_registration(const Reconstruction& rec, const SolveData& data, std::uint32_t frame, const char* pnp,
                        std::size_t pnp_inliers, std::size_t candidates, std::size_t fitted, const char* verdict) {
  if (!vecto::platform::environment_set("VECTO_CAMERA_SOLVE_TRACE")) return;
  std::size_t seen{};
  for (const auto o : data.by_frame[frame]) seen += rec.point_valid[data.observations[o].track];
  std::fprintf(stderr, "camera solve registration %u: pnp %s %zu/%zu, landmarks seen %zu, fit %zu within %.0f px, %s, focal %.1f\n",
               frame, pnp, pnp_inliers, candidates, seen, fitted, kInlierPx, verdict, rec.lens.focal);
}
bool register_frame(const Reconstruction& rec, const SolveData& data, std::uint32_t frame, SolvePose& pose, bool second_start) {
  std::vector<Eigen::Vector3d> world;
  std::vector<Eigen::Vector2d> normalised;
  std::vector<std::uint32_t> used;  // the observations behind `world`
  for (const auto o : data.by_frame[frame]) {
    const auto& ob = data.observations[o];
    if (!rec.point_valid[ob.track] || !rec.inlier[o]) continue;
    world.push_back(rec.points[ob.track]); normalised.push_back(rec.lens.normalise(ob.raw)); used.push_back(o);
  }
  if (world.size() < kRegisterInliers) {
    trace_registration(rec, data, frame, "skipped", 0, world.size(), 0, "rejected (too few landmarks)");
    return false;
  }
  SolvePose candidate = pose;
  const char* start = "ok";
  std::size_t pnp_inliers{};
  std::vector<std::uint32_t> fit;  // the PnP inliers' observations: the pose is fitted to them (all landmarks judge it)
  if (rec.rotation_only) {
    // Directions: the rotation aligning them with the frame's rays (no translation).
    if (const auto r = align_rays(world, normalised, rec.lens.focal, kInlierPx, 12)) {
      candidate.set(r->rotation, Eigen::Vector3d::Zero());
      pnp_inliers = r->inliers;
    } else if (!pose.registered) {
      trace_registration(rec, data, frame, "failed", 0, world.size(), 0, "rejected (no rotation, no prior pose)");
      return false;
    } else {
      start = "failed (neighbour start)";
    }
  } else if (const auto pnp = solve_pnp(world, normalised, rec.lens.focal, kInlierPx); pnp.ok) {
    candidate.set(pnp.rotation, pnp.translation);
    pnp_inliers = pnp.inliers;
    for (const auto i : pnp.inlier_indices) {
      if (i < used.size()) fit.push_back(used[i]);
    }
  } else if (!pose.registered) {
    trace_registration(rec, data, frame, "failed", pnp.inliers, world.size(), 0, "rejected (no PnP pose, no prior pose)");
    return false;  // a prior pose (neighbouring frame) is the fallback start
  } else {
    start = "failed (neighbour start)";
    pnp_inliers = pnp.inliers;
  }
  auto inliers = refine_pose(rec, data, frame, candidate, kInlierPx, fit.empty() ? nullptr : &fit);
  // The neighbouring registered frame's pose, fitted to every landmark, is a second start: on a distant, nearly
  // flat scene the PnP pose can sit where few landmarks fit (the dune shot: PnP 19 of 163 within the gate, the
  // neighbour's pose 140). The start that gathers more inliers wins.
  if (second_start && !rec.rotation_only && pose.registered && !fit.empty()) {
    SolvePose neighbour = pose;
    if (const auto n = refine_pose(rec, data, frame, neighbour, kInlierPx); n > inliers) {
      candidate = neighbour;
      inliers = n;
      start = "ok (neighbour start fits more)";
    }
  }
  if (!rec.rotation_only && inliers >= 4) {
    // Once more on every landmark observation the fitted pose places within the gate (the PnP sample's
    // threshold is tight, a neighbour start fits every landmark; the refined pose usually gathers more),
    // kept only when it gathers no fewer.
    std::vector<std::uint32_t> within;
    for (const auto o : used) {
      const auto& point = rec.points[data.observations[o].track];
      const Eigen::Vector3d c = candidate.apply(point);
      if (c.z() > 1e-12 && (rec.lens.pixel(c.head<2>() / c.z()) - data.observations[o].raw).norm() <= kInlierPx) within.push_back(o);
    }
    if (within.size() >= std::max<std::size_t>(fit.size(), 4)) {
      SolvePose wider = candidate;
      if (const auto n = refine_pose(rec, data, frame, wider, kInlierPx, &within); n >= inliers) {
        candidate = wider;
        inliers = n;
      }
    }
  }
  if (!FrameSupport{inliers, world.size()}.supported()) {
    trace_registration(rec, data, frame, start, pnp_inliers, world.size(), inliers, "rejected (pose fit support)");
    return false;
  }
  trace_registration(rec, data, frame, start, pnp_inliers, world.size(), inliers, "accepted");
  candidate.registered = true;
  pose = candidate;
  return true;
}
} // namespace

std::vector<bool> dense_frames(const SolveData& data) {
  constexpr std::uint32_t kDensityReach = 8;
  std::vector<bool> dense(data.frames, false);
  for (std::uint32_t f = 0; f < data.frames; ++f) {
    std::size_t densest{};
    for (auto g = f > kDensityReach ? f - kDensityReach : 0U; g < std::min(data.frames, f + kDensityReach + 1); ++g)
      densest = std::max(densest, data.by_frame[g].size());
    dense[f] = data.by_frame[f].size() >= 20 && 2 * data.by_frame[f].size() >= densest;
  }
  return dense;
}

bool learned_layout(const SolveData& data) {
  const auto dense = dense_frames(data);
  std::size_t observed{}, matched{};
  for (std::uint32_t f = 0; f < data.frames; ++f) {
    observed += !data.by_frame[f].empty();
    matched += dense[f];
  }
  return 2 * matched < observed;
}

std::vector<std::uint32_t> growth_frames(const SolveData& data, const std::vector<std::uint32_t>& keyframes) {
  // Keyframes ~20 frames apart give the landmarks wide baselines; growing over every matched frame of the
  // learned layout (the dense mode) was slower and no more accurate on the dune shot (STATUS steps 4-6).
  const auto mode = vecto::platform::environment_value("VECTO_CAMERA_SOLVE_KEYFRAMES");
  if (!mode || *mode != "dense" || !learned_layout(data)) return keyframes;
  const auto dense = dense_frames(data);
  std::vector<std::uint32_t> frames;
  for (std::uint32_t f = 0; f < data.frames; ++f) {
    if (dense[f]) frames.push_back(f);
  }
  return frames;
}

std::vector<std::uint32_t> select_keyframes(const SolveData& data, std::size_t limit) {
  std::vector<std::uint32_t> keyframes;
  const auto eligible = dense_frames(data);
  std::uint32_t current = 0;
  while (current < data.frames && !eligible[current]) ++current;
  if (current >= data.frames) return keyframes;
  keyframes.push_back(current);
  const double motion = .03 * data.diagonal();
  std::uint32_t previous = current;  // the last eligible frame visited
  for (std::uint32_t f = current + 1; f < data.frames; ++f) {
    if (!eligible[f]) continue;
    const auto s = shared_tracks(data, current, f);
    std::vector<double> flow;
    for (std::size_t i = 0; i < s.a.size(); ++i) flow.push_back((s.b[i] - s.a[i]).norm());
    const bool overlap_low = 2 * s.tracks.size() < data.by_frame[current].size() || s.tracks.size() < 30;
    if (overlap_low || median_of(flow) >= motion || f - current >= 30) {
      const auto pick = overlap_low && previous > current ? previous : f;
      keyframes.push_back(pick); current = pick;
    }
    previous = f;
  }
  std::uint32_t last = data.frames;
  while (last > 0 && !eligible[last - 1]) --last;
  if (last > 0 && last - 1 > keyframes.back()) keyframes.push_back(last - 1);
  if (keyframes.size() > limit && limit >= 2) {
    std::vector<std::uint32_t> thinned;
    for (std::size_t i = 0; i < limit; ++i) thinned.push_back(keyframes[i * (keyframes.size() - 1) / (limit - 1)]);
    thinned.erase(std::unique(thinned.begin(), thinned.end()), thinned.end());
    keyframes = std::move(thinned);
  }
  return keyframes;
}

Diagnosis diagnose(const SolveData& data, const SolveLens& lens, const std::vector<std::uint32_t>& keyframes, std::stop_token stop) {
  Diagnosis result;
  std::vector<double> parallaxes, transfers;
  // The pairs' two-view fits run in parallel (each seeds its own RANSAC); the verdicts are then taken in order.
  struct Pair final { std::size_t i{}, j{}; Shared shared; std::optional<TwoView> view; };
  std::vector<Pair> pairs;
  for (std::size_t i = 0; i < keyframes.size(); ++i) {
    for (std::size_t j = i + 1; j < keyframes.size() && j <= i + 4; ++j) pairs.push_back({i, j, {}, {}});
  }
  core::parallel_work(pairs.size(), pairs.size() * 65536, [&](std::size_t p) {
    if (stop.stop_requested()) return;
    auto& pair = pairs[p];
    pair.shared = shared_tracks(data, keyframes[pair.i], keyframes[pair.j]);
    if (pair.shared.tracks.size() < 30) return;
    std::vector<Eigen::Vector2d> a, b;
    for (std::size_t k = 0; k < pair.shared.tracks.size(); ++k) {
      a.push_back(lens.normalise(pair.shared.a[k]));
      b.push_back(lens.normalise(pair.shared.b[k]));
    }
    pair.view = two_view(a, b, lens.focal, 2);
  }, core::WorkOrder::dynamic);
  for (auto& pair : pairs) {
    if (stop.stop_requested() || !pair.view) continue;
    const auto& s = pair.shared;
    auto view = std::move(*pair.view);
    ++result.pairs;
    parallaxes.push_back(view.parallax);
    if (view.homography_inliers >= 8) transfers.push_back(view.transfer);
    result.best_parallax = std::max(result.best_parallax, view.parallax);
    const bool essential = view.essential && !view.homography_preferred() && view.parallax >= 1 && view.inliers.size() >= 30;
    if (essential) ++result.essential_pairs;
    if (view.homography_preferred()) ++result.homography_pairs;
    if (!essential) continue;
    std::vector<Eigen::Vector2d> inlier_raw;
    for (const auto k : view.inliers) inlier_raw.push_back(s.a[k]);
    const double score = double(view.inliers.size()) * std::min(1., view.parallax / 5.) * coverage(data, inlier_raw);
    if (!result.init || score > result.init->score)
      result.init = InitPair{keyframes[pair.i], keyframes[pair.j], std::move(view), s.tracks, score};
  }
  result.parallax = median_of(std::move(parallaxes));
  result.transfer = median_of(std::move(transfers));
  return result;
}

bool reconstruct_keyframes(Reconstruction& rec, const SolveData& data, const std::vector<std::uint32_t>& keyframes,
                           const InitPair& init, const GrowOptions& options, std::stop_token stop) {
  rec.poses.assign(data.frames, {});
  rec.points.assign(data.by_track.size(), Eigen::Vector3d::Zero());
  rec.point_valid.assign(data.by_track.size(), false);
  rec.inlier.assign(data.observations.size(), true);
  rec.rotation_only = false;
  rec.reference = init.a; rec.second = init.b;
  rec.poses[init.a].registered = true;
  rec.poses[init.b].set(init.view.rotation, init.view.translation);
  rec.poses[init.b].registered = true;
  for (const auto k : init.view.inliers) (void)triangulate_track(rec, data, init.tracks[k], kInitAngle);
  if (std::ranges::count(rec.point_valid, true) < 30) return false;
  BundleOptions pair; pair.frames = {init.a, init.b}; pair.iterations = 30;
  (void)bundle_adjust(rec, data, pair, stop);
  (void)reject_outliers(rec, data, kInlierPx);
  const bool trace = vecto::platform::environment_set("VECTO_CAMERA_SOLVE_TRACE");
  // A failed frame waits for the model to grow (`grown_at`: the registered count at its last attempt) and is
  // tried again at most kRegisterRetries times.
  std::vector<std::uint32_t> attempts(data.frames, 0);
  std::vector<std::size_t> grown_at(data.frames, 0);
  std::size_t registered = 2, since_global = 0, global_at = 2, globals = 0, retried = 0;
  // Seconds spent registering, in local and in global adjustments (the windowed growth's trace).
  double register_s{}, local_s{}, global_s{};
  const auto seconds_since = [](std::chrono::steady_clock::time_point began) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
  };
  const auto global = [&](int iterations) {
    const auto began = std::chrono::steady_clock::now();
    BundleOptions all;
    for (const auto k : keyframes) if (rec.poses[k].registered) all.frames.push_back(k);
    all.focal = options.focal; all.k1 = options.k1; all.k2 = options.k2; all.focal_prior = options.focal_prior;
    all.focal_prior_sigma = options.focal_prior_sigma; all.iterations = iterations;
    all.threads = options.threads;
    (void)bundle_adjust(rec, data, all, stop);
    const auto rejected = reject_outliers(rec, data, kInlierPx);
    // Tracks whose landmark the rejection removed, or that gained views, get a landmark again.
    const auto added = options.windowed ? triangulate_tracks(rec, data, kTriangulationAngle) : 0;
    if (trace && options.windowed)
      std::fprintf(stderr, "camera solve growth: global adjustment at %zu frames, %zu observations rejected, %zu landmarks added, %zu landmarks\n",
                   registered, rejected, added, std::size_t(std::ranges::count(rec.point_valid, true)));
    ++globals;
    global_s += seconds_since(began);
  };
  while (!stop.stop_requested() && registered < options.keyframe_limit) {
    // The unregistered keyframe with the most landmark correspondences (a failed one only after the model grew).
    std::uint32_t best = data.frames; std::size_t best_count = 0;
    for (const auto k : keyframes) {
      if (rec.poses[k].registered) continue;
      if (attempts[k] > kRegisterRetries || (attempts[k] > 0 && registered <= grown_at[k])) continue;
      const auto n = correspondences(rec, data, k);
      if (n > best_count) { best_count = n; best = k; }
    }
    if (best == data.frames || best_count < 12) {
      if (trace) {
        std::size_t left{};
        for (const auto k : keyframes) left += !rec.poses[k].registered;
        std::fprintf(stderr, "camera solve keyframes: growth stopped at %zu registered, %zu left, best %u with %zu landmarks\n",
                     registered, left, best, best_count);
        if (best < data.frames) trace_unreconstructed(rec, data, best);
      }
      break;
    }
    // Start from the nearest registered keyframe's pose (the PnP fallback).
    std::uint32_t nearest = rec.reference; std::uint32_t distance = data.frames;
    for (const auto k : keyframes)
      if (rec.poses[k].registered && std::uint32_t(std::abs(int(k) - int(best))) < distance) { distance = std::uint32_t(std::abs(int(k) - int(best))); nearest = k; }
    SolvePose pose = rec.poses[nearest];
    retried += attempts[best] > 0;
    const auto registering = std::chrono::steady_clock::now();
    const bool accepted = register_frame(rec, data, best, pose, options.second_start);
    register_s += seconds_since(registering);
    if (!accepted) {
      if (trace) {
        std::fprintf(stderr, "camera solve keyframes: %u failed to register (%zu landmarks, attempt %u)\n", best, best_count, attempts[best] + 1);
        if (options.windowed && attempts[best] == 0) trace_unreconstructed(rec, data, best);
      }
      ++attempts[best];
      grown_at[best] = registered;
      continue;
    }
    rec.poses[best] = pose;
    ++registered; ++since_global;
    // New landmarks seen from the new keyframe.
    for (const auto o : data.by_frame[best]) {
      const auto track = data.observations[o].track;
      if (!rec.point_valid[track]) (void)triangulate_track(rec, data, track, kTriangulationAngle);
    }
    std::vector<std::uint32_t> order;
    for (const auto k : keyframes) if (rec.poses[k].registered) order.push_back(k);
    BundleOptions local;
    local.iterations = options.windowed ? 10 : 15;
    if (options.windowed) {
      // Windowed local adjustment: the registered frames nearest in time to the new one free, the next
      // ones fixed, the rest left out; then the outliers on the free frames.
      std::ranges::stable_sort(order, {}, [&](std::uint32_t k) { return std::abs(std::int64_t(k) - std::int64_t(best)); });
      for (std::size_t i = 0; i < order.size() && i < kGrowthWindow + kGrowthFixed; ++i)
        (i < kGrowthWindow ? local.frames : local.fixed_frames).push_back(order[i]);
      const auto adjusting = std::chrono::steady_clock::now();
      local.threads = options.threads;
      (void)bundle_adjust(rec, data, local, stop);
      (void)reject_frame_outliers(rec, data, local.frames, kInlierPx);
      local_s += seconds_since(adjusting);
      if (registered >= global_at + std::max<std::size_t>(6, global_at / 10)) { global(10); global_at = registered; }
      continue;
    }
    // Local adjustment: the new keyframe and its registered neighbours in time; the others fixed.
    const auto at = std::size_t(std::ranges::find(order, best) - order.begin());
    for (std::size_t i = 0; i < order.size(); ++i)
      (i + 3 >= at && i <= at + 3 ? local.frames : local.fixed_frames).push_back(order[i]);
    (void)bundle_adjust(rec, data, local, stop);
    if (since_global >= 6) { global(25); since_global = 0; }
  }
  if (stop.stop_requested()) return false;
  if (options.windowed && registered + kGrowthStallFrames <= keyframes.size()) {
    // Growth stalled (the dune shot's ridge: the camera barely translates against distant terrain, so the
    // tracks there stay below the triangulation angle). The frames it registered on only a few landmarks on
    // its way into the stall leave the model, so the chunk fallback starts where this model is still well
    // supported and joins on the landmarks they share.
    std::size_t dropped{};
    for (const auto k : keyframes) {
      if (!rec.poses[k].registered || k == rec.reference || k == rec.second) continue;
      if (correspondences(rec, data, k) >= kWeakFrameLandmarks) continue;
      rec.poses[k].registered = false;
      ++dropped;
    }
    registered -= dropped;
    if (trace) std::fprintf(stderr, "camera solve growth: %zu frames on fewer than %zu landmarks left the model\n", dropped, kWeakFrameLandmarks);
  }
  global(options.windowed ? 25 : 50);  // windowed: the lens decision and the all-frame refinement follow
  if (trace && options.windowed)
    std::fprintf(stderr, "camera solve growth: %zu of %zu frames registered, %zu global adjustments, %zu retries; %.1f s registering, "
                 "%.1f s local, %.1f s global adjustments; f %.1f k1 %.4f\n", registered, keyframes.size(), globals, retried, register_s, local_s,
                 global_s, rec.lens.focal, rec.lens.k1);
  return true;
}

std::size_t triangulate_tracks(Reconstruction& rec, const SolveData& data, double min_angle) {
  std::size_t added{};
  for (std::uint32_t t = 0; t < data.by_track.size(); ++t)
    if (!rec.point_valid[t] && triangulate_track(rec, data, t, min_angle)) ++added;
  return added;
}

std::size_t reject_outliers(Reconstruction& rec, const SolveData& data, double gate_px) {
  std::size_t rejected{};
  std::vector<std::uint32_t> inliers(data.by_track.size(), 0);
  std::vector<bool> behind(data.by_track.size(), false);
  for (std::uint32_t o = 0; o < data.observations.size(); ++o) {
    const auto& ob = data.observations[o];
    if (!rec.point_valid[ob.track] || !rec.poses[ob.frame].registered || !rec.inlier[o]) continue;
    const double e = reprojection_error(rec, data, o);
    if (!std::isfinite(e)) { behind[ob.track] = true; continue; }
    if (e > gate_px) { rec.inlier[o] = false; ++rejected; }
    else ++inliers[ob.track];
  }
  for (std::uint32_t t = 0; t < data.by_track.size(); ++t)
    if (rec.point_valid[t] && (inliers[t] < 2 || behind[t])) rec.point_valid[t] = false;
  return rejected;
}

std::size_t readmit_observations(Reconstruction& rec, const SolveData& data, double gate_px, double min_angle) {
  std::size_t readmitted{};
  for (std::uint32_t o = 0; o < data.observations.size(); ++o) {
    const auto& ob = data.observations[o];
    if (rec.inlier[o] || !rec.poses[ob.frame].registered || !rec.point_valid[ob.track]) continue;
    if (reprojection_error(rec, data, o) <= gate_px) { rec.inlier[o] = true; ++readmitted; }
  }
  if (rec.rotation_only) return readmitted;
  std::vector<std::uint32_t> reset;
  for (std::uint32_t t = 0; t < data.by_track.size(); ++t) {
    if (rec.point_valid[t]) continue;
    reset.clear();
    for (const auto o : data.by_track[t])
      if (!rec.inlier[o] && rec.poses[data.observations[o].frame].registered) { rec.inlier[o] = true; reset.push_back(o); }
    if (reset.empty()) continue;
    if (!triangulate_track(rec, data, t, min_angle)) { for (const auto o : reset) rec.inlier[o] = false; continue; }
    for (const auto o : reset) {
      if (reprojection_error(rec, data, o) <= gate_px) ++readmitted;
      else rec.inlier[o] = false;
    }
  }
  return readmitted;
}

void register_frames(Reconstruction& rec, const SolveData& data, unsigned lanes, std::stop_token stop, bool second_start) {
  std::vector<std::uint32_t> pending;
  for (std::uint32_t f = 0; f < data.frames; ++f) if (!rec.poses[f].registered && data.by_frame[f].size() >= 6) pending.push_back(f);
  // Each frame starts from its nearest registered frame's pose; results are written to their own slots.
  std::vector<SolvePose> results(pending.size());
  std::vector<std::uint32_t> registered;
  for (std::uint32_t f = 0; f < data.frames; ++f) if (rec.poses[f].registered) registered.push_back(f);
  if (registered.empty()) return;
  const auto work = [&](std::size_t i) {
    if (stop.stop_requested()) return;
    const auto f = pending[i];
    const auto near = std::ranges::lower_bound(registered, f);
    std::uint32_t start = near == registered.end() ? registered.back() : *near;
    if (near != registered.begin() && (near == registered.end() || f - *std::prev(near) < *near - f)) start = *std::prev(near);
    SolvePose pose = rec.poses[start];
    if (register_frame(rec, data, f, pose, second_start)) results[i] = pose;
  };
  if (lanes > 1) core::parallel_work(pending.size(), pending.size() * 65536, work, core::WorkOrder::dynamic);
  else for (std::size_t i = 0; i < pending.size(); ++i) work(i);
  for (std::size_t i = 0; i < pending.size(); ++i) if (results[i].registered) rec.poses[pending[i]] = results[i];
}

FrameSupport frame_support(const Reconstruction& rec, const SolveData& data, std::uint32_t frame) {
  FrameSupport support;
  for (const auto o : data.by_frame[frame]) {
    if (!rec.point_valid[data.observations[o].track]) continue;
    ++support.observed;
    if (!rec.inlier[o]) continue;
    const double e = reprojection_error(rec, data, o);
    support.inliers += std::isfinite(e) && e <= kInlierPx;
  }
  return support;
}

Regate regate_frames(Reconstruction& rec, const SolveData& data, unsigned lanes, std::stop_token stop, const char* stage, bool trace,
                     bool second_start) {
  Regate result;
  std::vector<std::uint32_t> dropped;
  std::string text;
  for (std::uint32_t f = 0; f < data.frames; ++f) {
    if (!rec.poses[f].registered || f == rec.reference || f == rec.second) continue;
    const auto support = frame_support(rec, data, f);
    if (support.supported()) continue;
    if (trace && dropped.size() < 40) text += " " + std::to_string(f) + "(" + std::to_string(support.inliers) + "/" + std::to_string(support.observed) + ")";
    dropped.push_back(f);
    // Its observations were judged against an unsupported pose: all of them get their chance again.
    rec.poses[f].registered = false;
    for (const auto o : data.by_frame[f]) rec.inlier[o] = true;
  }
  result.dropped = dropped.size();
  if (dropped.empty()) return result;
  register_frames(rec, data, lanes, stop, second_start);
  for (const auto f : dropped) result.registered += rec.poses[f].registered;
  (void)reject_outliers(rec, data, kInlierPx);
  if (trace)
    std::fprintf(stderr, "camera solve gate (%s): %zu frames below %zu inliers / %.0f%% (frame(inliers/observed)):%s%s; %zu registered again\n", stage, dropped.size(),
                 kRegisterInliers, double(kRegisterSharePercent), text.c_str(), dropped.size() > 40 ? " ..." : "", result.registered);
  return result;
}

BundleReport refine_all(Reconstruction& rec, const SolveData& data, const BundleOptions& intrinsics, int iterations, std::stop_token stop,
                        unsigned threads) {
  // Frames holding only a few seeded tracks (between the learned front end's matched frames) add
  // cameras, not geometry: the adjustment covers the dense frames, and each sparse frame is then
  // placed on the adjusted points alone. With frame-to-frame tracks every frame is dense.
  const auto dense = dense_frames(data);
  BundleOptions all = intrinsics;
  all.threads = threads;
  all.frames.clear(); all.fixed_frames.clear();
  std::vector<std::uint32_t> sparse;
  for (std::uint32_t f = 0; f < data.frames; ++f) {
    if (!rec.poses[f].registered) continue;
    if (dense[f] || f == rec.reference || f == rec.second) all.frames.push_back(f);
    else sparse.push_back(f);
  }
  all.iterations = iterations;
  all.covariance = false;
  const auto report = bundle_adjust(rec, data, all, stop);
  std::vector<SolvePose> placed(sparse.size());
  core::parallel_work(sparse.size(), sparse.size() * 65536, [&](std::size_t i) {
    if (stop.stop_requested()) return;
    SolvePose pose = rec.poses[sparse[i]];
    (void)refine_pose(rec, data, sparse[i], pose, kInlierPx);
    placed[i] = pose;
  }, core::WorkOrder::dynamic);
  if (!stop.stop_requested())
    for (std::size_t i = 0; i < sparse.size(); ++i) rec.poses[sparse[i]] = placed[i];
  return report;
}
} // namespace vecto::motion_analysis
