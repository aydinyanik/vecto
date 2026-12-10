#include "vecto/core/dense_point_cloud.hpp"

#include "dense_cloud_learned.hpp"
#include "dense_cloud_match.hpp"
#include "dense_cloud_roma.hpp"
#include "vecto/core/camera_solve.hpp"
#include "vecto/core/multi_view_depth.hpp"
#include "vecto/core/optical_flow_estimation.hpp"
#include "vecto/core/tracking_lens.hpp"
#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <unordered_map>

namespace vecto::core {
namespace {
constexpr std::size_t kMaxKeyframes = 40;
constexpr std::size_t kMinKeyframeSpacing = 4;
constexpr std::size_t kMaxReach = 32;          // frames a path is followed each way
constexpr std::size_t kViewsEachWay = 16;      // solved frames a path is observed on, each way
constexpr double kMaxError = 1;                // RMS reprojection error, analysis pixels
constexpr double kOutlierError = 3;            // one frame beyond this may be dropped
constexpr double kPi = 3.14159265358979323846;
// Fusion of the keyframes' surfaces: a point stays when this many neighbouring keyframes measured
// the same depth at its pixel (within kAgreement of it), looking kNeighbours keyframes each way.
constexpr std::size_t kNeighbours = 3;
constexpr std::size_t kConfirmations = 2;
constexpr double kAgreement = .03;
// Direct matching: frames kept for it, the camera travel of the frames a keyframe is matched
// against (as shares of the keyframe's median landmark depth, one frame each way per share) and
// how far their view may turn from the keyframe's.
constexpr std::size_t kMatchFrames = 400;
constexpr double kMatchBaselines[] = {.04, .15, .5};
constexpr double kMatchTurn = 50;              // degrees
constexpr std::size_t kMatchLandmarks = 8;     // landmarks a keyframe needs to bound its depths
// The multi-view depth model reads a keyframe with frames around it, the nearest baselines first
// (shares of the keyframe's median landmark depth, one frame each way per share). Separately scaled
// windows agree less closely than matched depths, so fusion accepts a wider agreement.
constexpr double kLearnedBaselines[] = {.15, .5, .04};
constexpr double kLearnedAgreement = .05;
// Scale alignment between neighbouring keyframes' model depths (align_learned_scales): rounds, every
// this many grid nodes sampled, and the samples a keyframe needs to move.
constexpr std::size_t kLearnedAlignRounds = 4;
constexpr std::size_t kLearnedAlignStride = 7;
constexpr std::size_t kLearnedAlignSamples = 200;
// A measured surface's rim: a point with this many unmeasured grid pixels within two of it, whose
// colour is this far (of 255, any channel) from the measured points around it, is not part of that
// surface. Matching a patch fattens edges: sky beside a roofline is measured at the roof's depth.
// An untextured path point needs textured measurements on two opposite sides within this many grid
// nodes, and a depth between theirs (this much either way): see bridge_untextured().
constexpr std::int64_t kBridgeReach = 48;
constexpr double kBridgeDepth = .1;
constexpr std::size_t kRimGaps = 4;
constexpr int kRimColor = 48;
// A point's depth is replaced by the median of its grid neighbours' when it is this close to it.
constexpr double kSmoothing = .1;
// A confirmed point also needs this many confirmed grid neighbours at about its depth: single
// points and thin strings of them are what is left of a surface that was not measured.
constexpr std::size_t kSupport = 3;
constexpr double kSupportDepth = .05;
constexpr float kLost = std::numeric_limits<float>::quiet_NaN();

using Vec3 = std::array<double, 3>;

Vec3 operator-(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
double dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
double length(const Vec3& a) { return std::sqrt(dot(a, a)); }

// Row-major world -> camera rotation applied the other way (camera -> world).
Vec3 to_world(const std::array<double, 9>& r, const Vec3& v) {
  return {r[0] * v[0] + r[3] * v[1] + r[6] * v[2],
          r[1] * v[0] + r[4] * v[1] + r[7] * v[2],
          r[2] * v[0] + r[5] * v[1] + r[8] * v[2]};
}

std::uint32_t analysis_side(DenseCloudDensity density) noexcept {
  switch (density) {
    case DenseCloudDensity::low: return 540;
    case DenseCloudDensity::medium: return 720;
    case DenseCloudDensity::high: return 1080;
  }
  return 720;
}

std::uint32_t point_step(DenseCloudDensity density) noexcept {
  return density == DenseCloudDensity::low ? 3u : 2u;
}

// One pair of neighbouring frames: `forward` at the earlier frame's pixels, `backward` at the later's.
struct FlowPair final {
  std::vector<float> forward, backward;
};

// A path's position on one solved frame (analysis pixel indices; kLost where it has none).
struct View final {
  std::uint32_t camera{};
  std::vector<float> xy;
};

// The paths of one keyframe: `xy` is where each grid pixel is on the newest frame followed.
struct Chain final {
  std::size_t keyframe{};
  std::vector<float> grid;         // the grid pixels on the keyframe itself
  std::vector<float> xy;
  std::vector<std::uint8_t> color; // three bytes per grid pixel
  std::vector<View> views;         // views[0] is the keyframe
};

// What one keyframe measured: its grid of points (row-major, `columns` x `rows`) and each point's
// depth in the keyframe's camera (0 where the path was not measured).
struct Surface final {
  std::size_t frame{};
  std::uint32_t camera{};
  std::vector<std::uint8_t> color;  // three bytes per grid pixel
  std::vector<DenseCloudPoint> points;
  std::vector<float> depth;
  std::vector<std::uint8_t> kept;
};

struct Ray final {
  std::uint32_t camera{};
  Vec3 center{}, direction{};
  Point raw{};                     // the observation, source px
};

// The point nearest to every ray: sum (I - d d^T) X = sum (I - d d^T) C.
std::optional<Vec3> nearest_point(const Ray* rays, std::size_t count, std::size_t skip) {
  double a[6]{};  // xx, xy, xz, yy, yz, zz
  Vec3 b{};
  for (std::size_t i = 0; i < count; ++i) {
    if (i == skip) continue;
    const auto& d = rays[i].direction;
    const auto& c = rays[i].center;
    const double xx = 1 - d[0] * d[0], xy = -d[0] * d[1], xz = -d[0] * d[2];
    const double yy = 1 - d[1] * d[1], yz = -d[1] * d[2], zz = 1 - d[2] * d[2];
    a[0] += xx; a[1] += xy; a[2] += xz; a[3] += yy; a[4] += yz; a[5] += zz;
    b[0] += xx * c[0] + xy * c[1] + xz * c[2];
    b[1] += xy * c[0] + yy * c[1] + yz * c[2];
    b[2] += xz * c[0] + yz * c[1] + zz * c[2];
  }
  const double c00 = a[3] * a[5] - a[4] * a[4];
  const double c01 = a[2] * a[4] - a[1] * a[5];
  const double c02 = a[1] * a[4] - a[2] * a[3];
  const double determinant = a[0] * c00 + a[1] * c01 + a[2] * c02;
  // Parallel rays leave the depth undetermined.
  if (!(std::abs(determinant) > 1e-12)) return std::nullopt;
  const double c11 = a[0] * a[5] - a[2] * a[2];
  const double c12 = a[1] * a[2] - a[0] * a[4];
  const double c22 = a[0] * a[3] - a[1] * a[1];
  return Vec3{(c00 * b[0] + c01 * b[1] + c02 * b[2]) / determinant,
              (c01 * b[0] + c11 * b[1] + c12 * b[2]) / determinant,
              (c02 * b[0] + c12 * b[1] + c22 * b[2]) / determinant};
}
}  // namespace

std::array<std::uint32_t, 2> dense_cloud_analysis_size(std::uint32_t source_width,
    std::uint32_t source_height, DenseCloudDensity density) noexcept {
  const auto longer = std::max(source_width, source_height);
  const auto side = std::min(longer, analysis_side(density));
  if (!longer) return {0, 0};
  const auto scaled = [&](std::uint32_t value) {
    return std::max<std::uint32_t>(16, static_cast<std::uint32_t>(std::lround(double(value) * side / longer)));
  };
  return {scaled(source_width), scaled(source_height)};
}

struct DenseCloudBuilder::Impl final {
  std::shared_ptr<const CameraSolve> solve;
  std::vector<std::int64_t> pts;
  std::vector<std::int32_t> camera_of_frame;   // index into solve->cameras, -1 without one
  std::vector<bool> keyframe;
  std::vector<std::array<double, 9>> rotations; // per solved camera, row-major world -> camera
  DenseCloudSettings settings;
  std::uint32_t width{}, height{};
  double scale_x{1}, scale_y{1};               // source px per analysis px
  std::uint32_t step{2};
  std::size_t reach{};                         // frames a path is followed each way
  std::size_t view_step{1};                    // a path is observed every this many frames
  std::unique_ptr<OpticalFlowEstimator> forward_estimator, backward_estimator;

  std::size_t next{};                          // the frame add() expects
  std::vector<std::shared_ptr<const OpticalFlowLuma>> lumas;  // per frame; null where not kept for matching
  std::size_t luma_step{1};
  std::shared_ptr<const OpticalFlowLuma> previous;
  std::deque<FlowPair> window;                 // pairs [window_begin, next - 1); pair p joins frames p, p + 1
  std::size_t window_begin{};
  std::vector<Chain> chains;
  std::uint32_t columns{}, rows{};             // the grid of pixels every keyframe follows
  std::vector<Surface> surfaces;               // finished keyframes, in time order

  std::vector<DenseCloudPoint> points;
  std::unordered_map<std::uint64_t, std::uint32_t> cells;
  DenseCloudStats stats;

  // The multi-view depth model, when it measures the keyframes (use_learned_depth()).
  std::shared_ptr<MultiViewDepthEstimator> learned;
  std::uint32_t source_width{}, source_height{};
  std::vector<std::vector<std::size_t>> windows;  // per frame: a keyframe's companion frames
  std::vector<bool> needed;                       // frames the model reads
  // Auto Masks per keyframe: the grid nodes (row-major, columns x rows) left unmeasured.
  std::unordered_map<std::size_t, std::vector<std::uint8_t>> masked;
  std::vector<std::shared_ptr<const MultiViewDepthFrame>> inputs;  // per frame, at the model's input size
  // The learned dense matcher, when it measures the keyframes (use_dense_matcher()); `windows` and
  // `needed` then hold its partners, and its frames are kept at its grid size.
  std::shared_ptr<DenseMatcher> matcher;
  std::vector<std::shared_ptr<const DenseMatcherFrame>> matcher_inputs;
  double agreement{kAgreement};

  [[nodiscard]] const FlowPair& pair(std::size_t index) const { return window[index - window_begin]; }

  // Bilinear flow at a fractional pixel index.
  [[nodiscard]] std::array<float, 2> sample(const std::vector<float>& flow, float x, float y) const {
    const float fx = std::clamp(x, 0.f, float(width - 1));
    const float fy = std::clamp(y, 0.f, float(height - 1));
    const auto x0 = static_cast<std::size_t>(fx), y0 = static_cast<std::size_t>(fy);
    const auto x1 = std::min<std::size_t>(x0 + 1, width - 1), y1 = std::min<std::size_t>(y0 + 1, height - 1);
    const float tx = fx - float(x0), ty = fy - float(y0);
    const auto at = [&](std::size_t px, std::size_t py, std::size_t channel) {
      return flow[(py * width + px) * 2 + channel];
    };
    std::array<float, 2> result{};
    for (std::size_t channel = 0; channel < 2; ++channel) {
      const float top = at(x0, y0, channel) + (at(x1, y0, channel) - at(x0, y0, channel)) * tx;
      const float bottom = at(x0, y1, channel) + (at(x1, y1, channel) - at(x0, y1, channel)) * tx;
      result[channel] = top + (bottom - top) * ty;
    }
    return result;
  }

  // Moves every live path of `xy` along `flow`; a path whose return through `reverse` misses its
  // start (occlusion, or flow the estimator only interpolated) or that leaves the frame is lost.
  void advance(std::vector<float>& xy, const std::vector<float>& flow, const std::vector<float>& reverse) const {
    const std::size_t count = xy.size() / 2;
    constexpr std::size_t kBlock = 4096;
    parallel_work((count + kBlock - 1) / kBlock, count * 16, [&](std::size_t block) {
      const std::size_t end = std::min(count, (block + 1) * kBlock);
      for (std::size_t i = block * kBlock; i < end; ++i) {
        const float x = xy[i * 2], y = xy[i * 2 + 1];
        if (std::isnan(x)) continue;
        const auto move = sample(flow, x, y);
        const float nx = x + move[0], ny = y + move[1];
        bool kept = nx >= 0 && ny >= 0 && nx <= float(width - 1) && ny <= float(height - 1);
        if (kept) {
          const auto back = sample(reverse, nx, ny);
          const float ex = nx + back[0] - x, ey = ny + back[1] - y;
          const float tolerance = .5f + .05f * std::sqrt(move[0] * move[0] + move[1] * move[1]);
          kept = ex * ex + ey * ey <= tolerance * tolerance;
        }
        xy[i * 2] = kept ? nx : kLost;
        xy[i * 2 + 1] = kept ? ny : kLost;
      }
    });
  }

  void observe(Chain& chain, std::size_t frame) const {
    const auto camera = camera_of_frame[frame];
    if (camera < 0) return;
    const std::size_t distance = frame > chain.keyframe ? frame - chain.keyframe : chain.keyframe - frame;
    if (distance % view_step != 0 && distance != reach) return;
    chain.views.push_back({static_cast<std::uint32_t>(camera), chain.xy});
  }

  void start_chain(std::size_t frame, std::vector<std::uint8_t>&& rgb) {
    Chain chain;
    chain.keyframe = frame;
    const std::uint32_t margin = step;
    columns = (width - 2 * margin + step - 1) / step;
    rows = (height - 2 * margin + step - 1) / step;
    for (std::uint32_t y = margin; y + margin < height; y += step) {
      for (std::uint32_t x = margin; x + margin < width; x += step) {
        chain.grid.push_back(float(x));
        chain.grid.push_back(float(y));
        const std::size_t pixel = (std::size_t(y) * width + x) * 3;
        chain.color.insert(chain.color.end(), rgb.begin() + std::ptrdiff_t(pixel), rgb.begin() + std::ptrdiff_t(pixel + 3));
      }
    }
    chain.views.push_back({static_cast<std::uint32_t>(camera_of_frame[frame]), chain.grid});

    // Backwards through the frames already seen: pair p's backward flow leads from p + 1 to p.
    chain.xy = chain.grid;
    for (std::size_t back = 0; back < reach && frame > back && frame - back - 1 >= window_begin; ++back) {
      const std::size_t earlier = frame - back - 1;
      advance(chain.xy, pair(earlier).backward, pair(earlier).forward);
      observe(chain, earlier);
    }
    chain.xy = chain.grid;
    stats.paths += chain.grid.size() / 2;
    ++stats.keyframes;
    chains.push_back(std::move(chain));
  }

  // The measured point of one path, or none.
  [[nodiscard]] std::optional<DenseCloudPoint> triangulate(const Chain& chain, std::size_t index) const {
    constexpr std::size_t kMaxViews = 2 * kViewsEachWay + 4;
    Ray rays[kMaxViews];
    std::size_t count{};
    const auto& lens = solve->lens;
    for (const auto& view : chain.views) {
      const float x = view.xy[index * 2], y = view.xy[index * 2 + 1];
      if (std::isnan(x)) continue;
      // Pixel index -> the pixel's centre in source px.
      const Point raw{(double(x) + .5) * scale_x, (double(y) + .5) * scale_y};
      const auto ideal = tracking_lens_undistort(lens, raw);
      if (!ideal) continue;
      Vec3 direction{(ideal->x - lens.center.x) / lens.focal, (ideal->y - lens.center.y) / lens.focal, 1};
      const double norm = length(direction);
      direction = {direction[0] / norm, direction[1] / norm, direction[2] / norm};
      if (count == kMaxViews) break;
      rays[count++] = {view.camera, solve->cameras[view.camera].center, to_world(rotations[view.camera], direction), raw};
    }
    // The keyframe itself must be among the views: its pixel gives the point's colour and spacing.
    if (count < 2 || rays[0].camera != chain.views[0].camera) return std::nullopt;

    std::size_t skipped = count;  // no view dropped yet
    for (int attempt = 0; attempt < 2; ++attempt) {
      const auto point = nearest_point(rays, count, skipped);
      if (!point) return std::nullopt;
      double sum{}, worst{};
      std::size_t worst_view = count, used{};
      bool in_front = true;
      for (std::size_t i = 0; i < count; ++i) {
        if (i == skipped) continue;
        const auto projected = solved_project(solve->cameras[rays[i].camera], lens, *point);
        if (!projected) { in_front = false; break; }
        const double ex = (projected->x - rays[i].raw.x) / scale_x, ey = (projected->y - rays[i].raw.y) / scale_y;
        const double error = ex * ex + ey * ey;
        sum += error;
        ++used;
        if (i != 0 && error > worst) { worst = error; worst_view = i; }
      }
      if (!in_front) return std::nullopt;
      if (std::sqrt(sum / double(used)) > kMaxError) {
        // One frame may be wrong (a passing object, a blurred frame); the rest must still agree.
        const bool retry = attempt == 0 && used >= 3 && worst_view < count && worst > kOutlierError * kOutlierError;
        if (!retry) return std::nullopt;
        skipped = worst_view;
        continue;
      }
      // The widest angle between the keyframe's ray and another view's.
      const Vec3 reference = rays[0].center - *point;
      double widest{};
      for (std::size_t i = 1; i < count; ++i) {
        if (i == skipped) continue;
        const Vec3 other = rays[i].center - *point;
        const double cosine = dot(reference, other) / (length(reference) * length(other));
        widest = std::max(widest, std::acos(std::clamp(cosine, -1., 1.)));
      }
      const double angle = widest * 180 / kPi;
      if (!(angle >= settings.min_angle)) return std::nullopt;

      const auto& rotation = rotations[rays[0].camera];
      const Vec3 offset = *point - rays[0].center;
      const double depth = rotation[6] * offset[0] + rotation[7] * offset[1] + rotation[8] * offset[2];
      if (!(depth > 0) || !std::isfinite(depth)) return std::nullopt;
      DenseCloudPoint result;
      result.position = {float((*point)[0]), float((*point)[1]), float((*point)[2])};
      result.spacing = float(depth * double(step) * scale_x / lens.focal);
      result.color = {chain.color[index * 3], chain.color[index * 3 + 1], chain.color[index * 3 + 2]};
      result.angle = float(angle);
      result.camera = rays[0].camera;
      return result;
    }
    return std::nullopt;
  }

  // Overlapping keyframes see the same surface: one point per cell of the point's own spacing, the
  // one measured under the widest angle.
  void merge(const DenseCloudPoint& point) {
    const int level = static_cast<int>(std::floor(std::log2(double(point.spacing))));
    const double cell = std::ldexp(1., level);
    std::uint64_t key = static_cast<std::uint64_t>(static_cast<std::int64_t>(level)) * 0x9E3779B97F4A7C15ull;
    for (const float axis : point.position) {
      const auto index = static_cast<std::int64_t>(std::floor(double(axis) / cell));
      key = (key ^ static_cast<std::uint64_t>(index)) * 0xBF58476D1CE4E5B9ull;
      key ^= key >> 29;
    }
    const auto [found, added] = cells.try_emplace(key, static_cast<std::uint32_t>(points.size()));
    if (added) points.push_back(point);
    else if (point.angle > points[found->second].angle) points[found->second] = point;
  }

  [[nodiscard]] double depth_in(std::uint32_t camera, const std::array<float, 3>& position) const {
    const auto& rotation = rotations[camera];
    const auto& center = solve->cameras[camera].center;
    return rotation[6] * (double(position[0]) - center[0]) + rotation[7] * (double(position[1]) - center[1]) +
        rotation[8] * (double(position[2]) - center[2]);
  }

  // The keyframe's paths measured into a surface; fusion happens once every keyframe is in.
  void finish_chain(Chain& chain) {
    const std::size_t count = chain.grid.size() / 2;
    std::vector<std::optional<DenseCloudPoint>> measured(count);
    constexpr std::size_t kBlock = 1024;
    parallel_work((count + kBlock - 1) / kBlock, count * 256, [&](std::size_t block) {
      const std::size_t end = std::min(count, (block + 1) * kBlock);
      for (std::size_t i = block * kBlock; i < end; ++i) measured[i] = triangulate(chain, i);
    });
    Surface surface;
    surface.frame = chain.keyframe;
    surface.camera = chain.views[0].camera;
    surface.points.resize(count);
    surface.depth.assign(count, 0.f);
    for (std::size_t i = 0; i < count; ++i) {
      const auto& point = measured[i];
      if (!point || !(point->spacing > 0) || !std::isfinite(point->spacing)) continue;
      surface.points[i] = *point;
      surface.depth[i] = static_cast<float>(depth_in(surface.camera, point->position));
      ++stats.measured;
    }
    surface.color = std::move(chain.color);
    surfaces.push_back(std::move(surface));
  }

  // The keyframe matched directly against frames the camera has travelled away from (see
  // dense_cloud_match.hpp). Where that finds an unambiguous depth it replaces the path's: it does
  // not drift, and its wide baselines reach surfaces far ahead that no path of a few frames opens
  // an angle on. Elsewhere (plain surfaces) the path's point stays.
  // The depths of the solve's landmarks seen on `camera`, sorted; empty when there are too few.
  [[nodiscard]] std::vector<double> landmark_depths(std::uint32_t camera) const {
    std::vector<double> depths;
    for (const auto& track : solve->tracks) {
      if (track.state != SolvedTrackState::landmark) continue;
      const bool observed = std::any_of(track.observations.begin(), track.observations.end(),
          [&](const SolvedObservation& observation) { return observation.camera == camera && observation.inlier; });
      if (!observed) continue;
      const double depth = depth_in(camera, {float(track.position[0]), float(track.position[1]), float(track.position[2])});
      if (depth > 0) depths.push_back(depth);
    }
    if (depths.size() < kMatchLandmarks) return {};
    std::sort(depths.begin(), depths.end());
    return depths;
  }

  // Frames to measure keyframe `frame` against: per baseline share of the typical depth, one frame
  // each way whose camera has travelled nearest to it (within a factor of two) and whose view turned
  // at most kMatchTurn. `usable` says which frames may be chosen; at most `limit` frames.
  template <class Usable>
  [[nodiscard]] std::vector<std::size_t> sources(std::size_t frame, std::uint32_t camera, double typical,
      std::span<const double> shares, std::size_t limit, Usable&& usable) const {
    const auto& keyframe = solve->cameras[camera];
    const auto& axis = rotations[camera];
    const double turn = std::cos(kMatchTurn * kPi / 180);
    std::vector<std::size_t> chosen;
    for (const double share : shares) {
      for (const int way : {-1, 1}) {
        if (chosen.size() >= limit) return chosen;
        const double wanted = share * typical;
        double nearest = wanted;  // accept within a factor of two of the baseline
        std::optional<std::size_t> found;
        for (std::size_t other = 0; other < pts.size(); ++other) {
          const bool side = way < 0 ? other < frame : other > frame;
          if (!side || !usable(other) || camera_of_frame[other] < 0) continue;
          const auto index = static_cast<std::size_t>(camera_of_frame[other]);
          const auto& turned = rotations[index];
          if (axis[6] * turned[6] + axis[7] * turned[7] + axis[8] * turned[8] < turn) continue;
          const double travelled = length(solve->cameras[index].center - keyframe.center);
          if (travelled < wanted * .5 || travelled > wanted * 2) continue;
          const double off = std::abs(travelled - wanted);
          if (off < nearest) {
            nearest = off;
            found = other;
          }
        }
        if (found && std::find(chosen.begin(), chosen.end(), *found) == chosen.end()) chosen.push_back(*found);
      }
    }
    return chosen;
  }

  void match(Surface& surface) {
    // The depths to try: around what the solve's landmarks on this frame span.
    const auto depths = landmark_depths(surface.camera);
    if (depths.empty()) return;
    const double typical = depths[depths.size() / 2];

    DenseMatchRequest request;
    request.solve = solve.get();
    request.luma = lumas[surface.frame];
    request.camera = surface.camera;
    request.scale_x = scale_x;
    request.scale_y = scale_y;
    request.step = step;
    request.columns = columns;
    request.rows = rows;
    request.near = depths[depths.size() / 50] * .5;
    request.far = depths[depths.size() - 1 - depths.size() / 50] * 2.5;
    request.min_angle = settings.min_angle;

    // One frame each way per baseline: the kept frame whose camera has travelled nearest to it.
    const auto chosen = sources(surface.frame, surface.camera, typical, kMatchBaselines, std::size(kMatchBaselines) * 2,
        [&](std::size_t frame) { return lumas[frame] != nullptr; });
    if (chosen.size() < 2) return;
    for (const std::size_t frame : chosen) {
      request.sources.push_back({lumas[frame], static_cast<std::uint32_t>(camera_of_frame[frame])});
    }

    const auto matches = match_keyframe(request);
    for (std::size_t i = 0; i < matches.size(); ++i) {
      const auto& found = matches[i];
      if (!(found.depth > 0)) continue;
      DenseCloudPoint point;
      point.position = found.position;
      point.spacing = float(double(found.depth) * double(step) * scale_x / solve->lens.focal);
      point.color = {surface.color[i * 3], surface.color[i * 3 + 1], surface.color[i * 3 + 2]};
      point.angle = found.angle;
      point.camera = surface.camera;
      surface.points[i] = point;
      surface.depth[i] = found.depth;
      ++stats.matched;
    }
  }

  // The keyframe's depth from the multi-view depth model: the keyframe and its companions in one
  // window, the keyframe's map scaled to the solve by its landmarks.
  void learn(Surface& surface) {
    const auto& companions = windows[surface.frame];
    std::vector<MultiViewDepthFrame> window;
    window.push_back(*inputs[surface.frame]);
    std::vector<std::uint32_t> cameras;
    for (const std::size_t frame : companions) {
      window.push_back(*inputs[frame]);
      cameras.push_back(static_cast<std::uint32_t>(camera_of_frame[frame]));
    }
    if (cameras.empty()) return;
    const auto results = learned->estimate(window);
    if (results.empty()) return;

    LearnedDepthRequest request;
    request.solve = solve.get();
    request.camera = surface.camera;
    request.result = &results.front();
    request.source_width = source_width;
    request.source_height = source_height;
    request.scale_x = scale_x;
    request.scale_y = scale_y;
    request.step = step;
    request.columns = columns;
    request.rows = rows;
    request.companions = std::move(cameras);
    request.min_angle = settings.min_angle;
    const auto measured = measure_learned_keyframe(request);
    if (!(measured.scale > 0)) {
      ++stats.unscaled;
      return;
    }
    for (std::size_t i = 0; i < measured.nodes.size(); ++i) {
      const auto& found = measured.nodes[i];
      if (!(found.depth > 0)) continue;
      DenseCloudPoint point;
      point.position = found.position;
      point.spacing = float(double(found.depth) * double(step) * scale_x / solve->lens.focal);
      point.color = {surface.color[i * 3], surface.color[i * 3 + 1], surface.color[i * 3 + 2]};
      point.angle = found.angle;
      point.camera = surface.camera;
      surface.points[i] = point;
      surface.depth[i] = found.depth;
      ++stats.learned;
    }
  }

  // The model's windows are scaled to the solve one by one, so neighbouring keyframes disagree by a few
  // percent and draw as offset layers (the dune shot). Each keyframe moves halfway to the median depth
  // its neighbours measured at its points, a few rounds; moves are along its own rays (about its
  // camera), so its points keep their pixels.
  void align_learned_scales() {
    for (std::size_t round = 0; round < kLearnedAlignRounds; ++round) {
      std::vector<double> factors(surfaces.size(), 1.);
      for (std::size_t index = 0; index < surfaces.size(); ++index) {
        const auto& surface = surfaces[index];
        const std::size_t first = index > kNeighbours ? index - kNeighbours : 0;
        const std::size_t last = std::min(surfaces.size() - 1, index + kNeighbours);
        std::vector<double> ratios;
        for (std::size_t i = 0; i < surface.points.size(); i += kLearnedAlignStride) {
          if (!(surface.depth[i] > 0)) continue;
          const auto& point = surface.points[i];
          const std::array<double, 3> world{point.position[0], point.position[1], point.position[2]};
          for (std::size_t other = first; other <= last; ++other) {
            if (other == index) continue;
            const auto& neighbour = surfaces[other];
            const auto pixel = solved_project(solve->cameras[neighbour.camera], solve->lens, world);
            if (!pixel) continue;
            const auto nx = std::llround((pixel->x / scale_x - .5 - double(step)) / double(step));
            const auto ny = std::llround((pixel->y / scale_y - .5 - double(step)) / double(step));
            if (nx < 0 || ny < 0 || nx >= std::int64_t(columns) || ny >= std::int64_t(rows)) continue;
            const float theirs = neighbour.depth[std::size_t(ny) * columns + std::size_t(nx)];
            const double mine = depth_in(neighbour.camera, point.position);
            if (theirs > 0 && mine > 0) ratios.push_back(double(theirs) / mine);
          }
        }
        if (ratios.size() < kLearnedAlignSamples) continue;
        std::nth_element(ratios.begin(), ratios.begin() + std::ptrdiff_t(ratios.size() / 2), ratios.end());
        factors[index] = std::sqrt(ratios[ratios.size() / 2]);  // halfway, in ratio
      }
      for (std::size_t index = 0; index < surfaces.size(); ++index) {
        const double factor = factors[index];
        if (factor == 1.) continue;
        auto& surface = surfaces[index];
        const auto& center = solve->cameras[surface.camera].center;
        for (std::size_t i = 0; i < surface.points.size(); ++i) {
          if (!(surface.depth[i] > 0)) continue;
          auto& point = surface.points[i];
          for (std::size_t axis = 0; axis < 3; ++axis) {
            point.position[axis] = static_cast<float>(center[axis] + (double(point.position[axis]) - center[axis]) * factor);
          }
          point.spacing = static_cast<float>(double(point.spacing) * factor);
          surface.depth[i] = static_cast<float>(double(surface.depth[i]) * factor);
        }
      }
    }
  }

  // The keyframe's depth from the learned dense matcher: matched against its partners and triangulated
  // from the solved cameras (dense_cloud_roma.cpp).
  void match_with_model(Surface& surface) {
    MatchedDepthRequest request;
    request.solve = solve.get();
    request.camera = surface.camera;
    request.frame = matcher_inputs[surface.frame].get();
    for (const std::size_t frame : windows[surface.frame]) {
      request.partners.push_back({static_cast<std::uint32_t>(camera_of_frame[frame]), matcher_inputs[frame].get()});
    }
    if (!request.frame || request.partners.size() < 2) return;
    request.source_width = source_width;
    request.source_height = source_height;
    request.scale_x = scale_x;
    request.scale_y = scale_y;
    request.step = step;
    request.columns = columns;
    request.rows = rows;
    request.min_angle = settings.min_angle;
    const auto measured = measure_matched_keyframe(request, *matcher);
    for (std::size_t i = 0; i < measured.nodes.size(); ++i) {
      const auto& found = measured.nodes[i];
      if (!(found.depth > 0)) continue;
      DenseCloudPoint point;
      point.position = found.position;
      point.spacing = float(double(found.depth) * double(step) * scale_x / solve->lens.focal);
      point.color = {surface.color[i * 3], surface.color[i * 3 + 1], surface.color[i * 3 + 2]};
      point.angle = found.angle;
      point.camera = surface.camera;
      surface.points[i] = point;
      surface.depth[i] = found.depth;
      ++stats.model_matched;
    }
  }

  // A frame at the model's input size (bilinear from the analysis frame).
  [[nodiscard]] std::shared_ptr<const MultiViewDepthFrame> model_input(const std::vector<std::uint8_t>& rgb) const {
    const auto size = multi_view_depth_input_size(source_width, source_height);
    auto input = std::make_shared<MultiViewDepthFrame>();
    input->width = size[0];
    input->height = size[1];
    input->rgb = resize_rgb(rgb, width, height, size[0], size[1]);
    return input;
  }

  // A keyframe's grid and colours, measured later by the model.
  void start_learned_surface(std::size_t frame, const std::vector<std::uint8_t>& rgb) {
    const std::uint32_t margin = step;
    columns = (width - 2 * margin + step - 1) / step;
    rows = (height - 2 * margin + step - 1) / step;
    Surface surface;
    surface.frame = frame;
    surface.camera = static_cast<std::uint32_t>(camera_of_frame[frame]);
    for (std::uint32_t y = margin; y + margin < height; y += step) {
      for (std::uint32_t x = margin; x + margin < width; x += step) {
        const std::size_t pixel = (std::size_t(y) * width + x) * 3;
        surface.color.insert(surface.color.end(), rgb.begin() + std::ptrdiff_t(pixel), rgb.begin() + std::ptrdiff_t(pixel + 3));
      }
    }
    surface.points.resize(surface.color.size() / 3);
    surface.depth.assign(surface.points.size(), 0.f);
    stats.paths += surface.points.size();
    ++stats.keyframes;
    surfaces.push_back(std::move(surface));
  }

  // Optical flow across a pixel without texture of its own (dense_pixel_textured) only interpolates
  // its surroundings. Between measured surfaces that is a fair guess (a plain wall inside its window
  // frames), but sky beside a ridge only borrows the ridge's motion and lands on the crest. Such a
  // point stays only where textured measurements lie on two opposite sides of it (left and right, or
  // above and below, within kBridgeReach nodes) and its depth lies between theirs.
  void bridge_untextured(Surface& surface) const {
    const auto& luma = lumas[surface.frame];
    if (!luma) return;
    const std::uint32_t margin = step;
    std::vector<std::uint8_t> textured(surface.depth.size(), 0);
    parallel_work(rows, std::size_t(columns) * rows * 32, [&](std::size_t row) {
      for (std::uint32_t column = 0; column < columns; ++column) {
        const std::size_t index = row * columns + column;
        if (!(surface.depth[index] > 0)) continue;
        const auto x = margin + column * step, y = margin + static_cast<std::uint32_t>(row) * step;
        textured[index] = dense_pixel_textured(*luma, x, y) ? 1 : 0;
      }
    });
    const std::vector<float> measured = surface.depth;
    parallel_work(rows, std::size_t(columns) * rows * 16, [&](std::size_t row) {
      for (std::uint32_t column = 0; column < columns; ++column) {
        const std::size_t index = row * columns + column;
        if (!(measured[index] > 0) || textured[index]) continue;
        // The depth of the nearest textured measurement along one direction, 0 without one.
        const auto support = [&](int dx, int dy) {
          for (std::int64_t k = 1; k <= kBridgeReach; ++k) {
            const auto x = std::int64_t(column) + dx * k, y = std::int64_t(row) + dy * k;
            if (x < 0 || y < 0 || x >= std::int64_t(columns) || y >= std::int64_t(rows)) return 0.f;
            const std::size_t other = std::size_t(y) * columns + std::size_t(x);
            if (textured[other] && measured[other] > 0) return measured[other];
          }
          return 0.f;
        };
        const auto between = [&](float a, float b) {
          if (!(a > 0) || !(b > 0)) return false;
          const float low = std::min(a, b) * float(1 - kBridgeDepth), high = std::max(a, b) * float(1 + kBridgeDepth);
          return measured[index] >= low && measured[index] <= high;
        };
        if (!between(support(-1, 0), support(1, 0)) && !between(support(0, -1), support(0, 1))) surface.depth[index] = 0;
      }
    });
  }

  void trim_rim(Surface& surface) const {
    const std::vector<float> measured = surface.depth;
    parallel_work(rows, std::size_t(columns) * rows * 32, [&](std::size_t row) {
      for (std::uint32_t column = 0; column < columns; ++column) {
        const std::size_t index = row * columns + column;
        if (!(measured[index] > 0)) continue;
        std::size_t gaps{}, around{};
        int sum[3]{};
        for (int dy = -2; dy <= 2; ++dy) {
          for (int dx = -2; dx <= 2; ++dx) {
            const auto x = static_cast<std::int64_t>(column) + dx, y = static_cast<std::int64_t>(row) + dy;
            if ((dx == 0 && dy == 0) || x < 0 || y < 0 || x >= std::int64_t(columns) || y >= std::int64_t(rows)) continue;
            const std::size_t other = std::size_t(y) * columns + std::size_t(x);
            if (!(measured[other] > 0)) {
              ++gaps;
              continue;
            }
            ++around;
            for (std::size_t channel = 0; channel < 3; ++channel) sum[channel] += surface.color[other * 3 + channel];
          }
        }
        if (gaps < kRimGaps || around == 0) continue;
        int apart{};
        for (std::size_t channel = 0; channel < 3; ++channel) {
          apart = std::max(apart, std::abs(int(surface.color[index * 3 + channel]) - sum[channel] / int(around)));
        }
        if (apart > kRimColor) surface.depth[index] = 0;
      }
    });
  }

  // Flow noise moves single points off their surface. A point close to the median depth of its
  // grid neighbours takes that depth (along its own viewing ray); one far from it is an edge or
  // an outlier and is left for the fusion to judge.
  void smooth(Surface& surface) const {
    const auto& center = solve->cameras[surface.camera].center;
    const std::vector<float> original = surface.depth;
    parallel_work(rows, std::size_t(columns) * rows * 16, [&](std::size_t row) {
      for (std::uint32_t column = 0; column < columns; ++column) {
        const std::size_t index = row * columns + column;
        const float own = original[index];
        if (!(own > 0)) continue;
        float nearby[9];
        std::size_t found{};
        for (int dy = -1; dy <= 1; ++dy) {
          for (int dx = -1; dx <= 1; ++dx) {
            const auto x = static_cast<std::int64_t>(column) + dx, y = static_cast<std::int64_t>(row) + dy;
            if (x < 0 || y < 0 || x >= std::int64_t(columns) || y >= std::int64_t(rows)) continue;
            const float depth = original[std::size_t(y) * columns + std::size_t(x)];
            if (depth > 0) nearby[found++] = depth;
          }
        }
        if (found < 3) continue;
        std::nth_element(nearby, nearby + found / 2, nearby + found);
        const float median = nearby[found / 2];
        if (std::abs(median - own) > float(kSmoothing) * own) continue;
        auto& point = surface.points[index];
        const double scale = double(median) / double(own);
        for (std::size_t axis = 0; axis < 3; ++axis) {
          point.position[axis] = static_cast<float>(center[axis] + (double(point.position[axis]) - center[axis]) * scale);
        }
        point.spacing = static_cast<float>(double(point.spacing) * scale);
        surface.depth[index] = median;
      }
    });
  }

  // The surface normal of every kept point: across its kept grid neighbours (two cells away where
  // they lie on the same surface, which is steadier than the adjacent ones), turned to face the
  // keyframe's camera. A point without neighbours on both grid axes faces the camera. Meshing
  // (Point Cloud > Mesh) and relighting read it.
  void face(Surface& surface) const {
    const auto& center = solve->cameras[surface.camera].center;
    parallel_work(rows, std::size_t(columns) * rows * 24, [&](std::size_t row) {
      for (std::uint32_t column = 0; column < columns; ++column) {
        const std::size_t index = row * columns + column;
        if (!surface.kept[index]) continue;
        auto& point = surface.points[index];
        const float own = surface.depth[index];

        // The kept neighbour `reach` cells along (dx, dy) that lies on this point's surface.
        const auto neighbour = [&](int dx, int dy) -> const DenseCloudPoint* {
          for (const int reach : {2, 1}) {
            const auto x = static_cast<std::int64_t>(column) + dx * reach;
            const auto y = static_cast<std::int64_t>(row) + dy * reach;
            if (x < 0 || y < 0 || x >= std::int64_t(columns) || y >= std::int64_t(rows)) continue;
            const std::size_t other = std::size_t(y) * columns + std::size_t(x);
            if (!surface.kept[other]) continue;
            if (std::abs(surface.depth[other] - own) > float(kSmoothing) * float(reach) * own) continue;
            return &surface.points[other];
          }
          return nullptr;
        };
        const auto span = [&](int dx, int dy) -> std::optional<Vec3> {
          const auto* before = neighbour(-dx, -dy);
          const auto* after = neighbour(dx, dy);
          if (!before && !after) return std::nullopt;
          const auto& from = before ? before->position : point.position;
          const auto& to = after ? after->position : point.position;
          return Vec3{double(to[0]) - from[0], double(to[1]) - from[1], double(to[2]) - from[2]};
        };

        Vec3 towards{center[0] - point.position[0], center[1] - point.position[1], center[2] - point.position[2]};
        Vec3 normal = towards;
        const auto across = span(1, 0);
        const auto down = span(0, 1);
        if (across && down) {
          const Vec3 crossed{(*across)[1] * (*down)[2] - (*across)[2] * (*down)[1],
                             (*across)[2] * (*down)[0] - (*across)[0] * (*down)[2],
                             (*across)[0] * (*down)[1] - (*across)[1] * (*down)[0]};
          const double facing = crossed[0] * towards[0] + crossed[1] * towards[1] + crossed[2] * towards[2];
          if (facing != 0) {
            const double sign = facing > 0 ? 1 : -1;
            normal = {crossed[0] * sign, crossed[1] * sign, crossed[2] * sign};
          }
        }
        const double length = std::sqrt(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
        if (!(length > 0)) continue;
        for (std::size_t axis = 0; axis < 3; ++axis) point.normal[axis] = static_cast<float>(normal[axis] / length);
      }
    });
  }

  // A measured point is a surface only when other keyframes saw that surface too. Seen from a
  // neighbouring keyframe, the point either lies at the depth that keyframe measured at its pixel
  // (confirmed), behind it (hidden there: no evidence) or in front of it (that keyframe looked
  // straight through the point: it floats in free space). Moving objects and wrong depths along
  // the camera's path fail this; they would otherwise hang in front of the camera as large blobs.
  void confirm(std::size_t index) {
    auto& surface = surfaces[index];
    const std::size_t first = index > kNeighbours ? index - kNeighbours : 0;
    const std::size_t last = std::min(surfaces.size() - 1, index + kNeighbours);
    const std::size_t needed = std::min(kConfirmations, last - first);
    surface.kept.assign(surface.points.size(), 0);
    const std::uint32_t margin = step;
    parallel_work(rows, std::size_t(columns) * rows * 64, [&](std::size_t row) {
      for (std::uint32_t column = 0; column < columns; ++column) {
        const std::size_t own = row * columns + column;
        if (!(surface.depth[own] > 0)) continue;
        const auto& point = surface.points[own];
        const Vec3 world{point.position[0], point.position[1], point.position[2]};
        std::size_t confirmed{}, seen_through{};
        for (std::size_t other = first; other <= last; ++other) {
          if (other == index) continue;
          const auto& neighbour = surfaces[other];
          const auto pixel = solved_project(solve->cameras[neighbour.camera], solve->lens, world);
          if (!pixel) continue;
          // Source px -> analysis pixel index -> the grid node nearest to it.
          const double gx = (pixel->x / scale_x - .5 - double(margin)) / double(step);
          const double gy = (pixel->y / scale_y - .5 - double(margin)) / double(step);
          const auto nx = std::llround(gx), ny = std::llround(gy);
          if (nx < 0 || ny < 0 || nx >= std::int64_t(columns) || ny >= std::int64_t(rows)) continue;
          const float theirs = neighbour.depth[std::size_t(ny) * columns + std::size_t(nx)];
          if (!(theirs > 0)) continue;
          const double mine = depth_in(neighbour.camera, point.position);
          const double difference = (mine - double(theirs)) / double(theirs);
          if (std::abs(difference) <= agreement) ++confirmed;
          else if (difference < 0) ++seen_through;
        }
        const bool supported = confirmed >= needed && (seen_through == 0 || confirmed > seen_through);
        surface.kept[own] = supported ? 1 : 0;
      }
    });
  }

  void despeckle(Surface& surface) const {
    const std::vector<std::uint8_t> confirmed = surface.kept;
    parallel_work(rows, std::size_t(columns) * rows * 16, [&](std::size_t row) {
      for (std::uint32_t column = 0; column < columns; ++column) {
        const std::size_t index = row * columns + column;
        if (!confirmed[index]) continue;
        const float own = surface.depth[index];
        std::size_t support{};
        for (int dy = -1; dy <= 1; ++dy) {
          for (int dx = -1; dx <= 1; ++dx) {
            const auto x = static_cast<std::int64_t>(column) + dx, y = static_cast<std::int64_t>(row) + dy;
            if ((dx == 0 && dy == 0) || x < 0 || y < 0 || x >= std::int64_t(columns) || y >= std::int64_t(rows)) continue;
            const std::size_t other = std::size_t(y) * columns + std::size_t(x);
            if (confirmed[other] && std::abs(surface.depth[other] - own) <= float(kSupportDepth) * own) ++support;
          }
        }
        if (support < kSupport) surface.kept[index] = 0;
      }
    });
  }

  // A keyframe's grid nodes on Auto Masks pixels (people, animals, vehicles, the sky).
  void keep_masked(std::size_t frame, const std::vector<std::uint8_t>& mask) {
    if (mask.size() != std::size_t(width) * height) return;
    const std::uint32_t margin = step;
    std::vector<std::uint8_t> nodes;
    bool any = false;
    for (std::uint32_t y = margin; y + margin < height; y += step) {
      for (std::uint32_t x = margin; x + margin < width; x += step) {
        nodes.push_back(mask[std::size_t(y) * width + x] ? 1 : 0);
        any = any || nodes.back();
      }
    }
    if (any) masked[frame] = std::move(nodes);
  }

  // Masked nodes stay unmeasured, whatever measured them.
  void unmask(Surface& surface) const {
    const auto found = masked.find(surface.frame);
    if (found == masked.end()) return;
    const auto& nodes = found->second;
    for (std::size_t i = 0; i < nodes.size() && i < surface.depth.size(); ++i) {
      if (nodes[i]) surface.depth[i] = 0.f;
    }
  }

  void fuse(std::stop_token stop) {
    for (auto& surface : surfaces) {
      if (stop.stop_requested()) return;
      if (matcher) {
        match_with_model(surface);
      } else if (learned) {
        learn(surface);
      } else {
        match(surface);
        bridge_untextured(surface);
      }
      unmask(surface);
      trim_rim(surface);
    }
    if (learned) align_learned_scales();
    for (auto& surface : surfaces) smooth(surface);
    for (std::size_t index = 0; index < surfaces.size(); ++index) confirm(index);
    for (auto& surface : surfaces) despeckle(surface);
    for (auto& surface : surfaces) face(surface);
    for (const auto& surface : surfaces) {
      for (std::size_t i = 0; i < surface.points.size(); ++i) {
        if (!surface.kept[i]) continue;
        ++stats.confirmed;
        merge(surface.points[i]);
      }
    }
    surfaces.clear();
  }
};

DenseCloudBuilder::DenseCloudBuilder(std::shared_ptr<const CameraSolve> solve, std::vector<std::int64_t> frame_pts,
    std::uint32_t source_width, std::uint32_t source_height, DenseCloudSettings settings)
    : impl_(std::make_unique<Impl>()) {
  auto& s = *impl_;
  if (!solve || solve->outcome != CameraSolveOutcome::camera_and_depth || !(solve->lens.focal > 0))
    throw std::runtime_error("Dense Point Cloud needs a solve with camera and depth");
  if (!valid_dense_cloud_settings(settings)) throw std::runtime_error("Invalid Dense Point Cloud settings");
  s.forward_estimator = make_optical_flow_estimator();
  s.backward_estimator = make_optical_flow_estimator();
  if (!s.forward_estimator || !s.backward_estimator) throw std::runtime_error("Optical flow is unavailable");

  s.solve = std::move(solve);
  s.pts = std::move(frame_pts);
  s.settings = settings;
  const auto size = dense_cloud_analysis_size(source_width, source_height, settings.density);
  s.width = size[0];
  s.height = size[1];
  if (s.width < 16 || s.height < 16) throw std::runtime_error("The footage is too small for a Dense Point Cloud");
  s.scale_x = double(source_width) / s.width;
  s.scale_y = double(source_height) / s.height;
  s.source_width = source_width;
  s.source_height = source_height;
  s.step = point_step(settings.density);

  s.rotations.reserve(s.solve->cameras.size());
  for (const auto& camera : s.solve->cameras) s.rotations.push_back(solved_rotation_matrix(camera.rotation));

  // Keyframes: evenly spread over the solved frames, in the middle of each stretch.
  std::vector<std::size_t> solved;
  s.camera_of_frame.assign(s.pts.size(), -1);
  for (std::size_t frame = 0; frame < s.pts.size(); ++frame) {
    const auto& cameras = s.solve->cameras;
    const auto found = std::lower_bound(cameras.begin(), cameras.end(), s.pts[frame],
        [](const SolvedCamera& camera, std::int64_t pts) { return camera.pts < pts; });
    if (found == cameras.end() || found->pts != s.pts[frame]) continue;
    s.camera_of_frame[frame] = static_cast<std::int32_t>(found - cameras.begin());
    solved.push_back(frame);
  }
  if (solved.size() < 2) throw std::runtime_error("Dense Point Cloud needs at least two solved frames");
  const std::size_t spacing = std::max(kMinKeyframeSpacing, (solved.size() + kMaxKeyframes - 1) / kMaxKeyframes);
  // Twice the spacing: longer paths drift more through the chained flow than their wider baseline
  // gains (city walk: depth against landmarks 2.8 % median at 16 frames, 3.4 % at 32).
  s.reach = std::min(kMaxReach, 2 * spacing);
  s.view_step = (s.reach + kViewsEachWay - 1) / kViewsEachWay;
  s.keyframe.assign(s.pts.size(), false);
  s.lumas.resize(s.pts.size());
  s.luma_step = (s.pts.size() + kMatchFrames - 1) / kMatchFrames;
  for (std::size_t i = std::min(spacing / 2, solved.size() - 1); i < solved.size(); i += spacing) s.keyframe[solved[i]] = true;
  s.stats.frames = s.pts.size();
}

DenseCloudBuilder::~DenseCloudBuilder() = default;

std::size_t DenseCloudBuilder::frames() const noexcept { return impl_->pts.size(); }

std::array<std::uint32_t, 2> DenseCloudBuilder::analysis_size() const noexcept { return {impl_->width, impl_->height}; }

void DenseCloudBuilder::use_learned_depth(std::shared_ptr<MultiViewDepthEstimator> model) {
  auto& s = *impl_;
  if (s.next != 0) throw std::logic_error("Learned depth must be chosen before the first frame");
  if (!model) return;
  const std::size_t companions = std::max<std::size_t>(model->max_window(), 2) - 1;
  s.windows.assign(s.pts.size(), {});
  s.needed.assign(s.pts.size(), false);
  s.inputs.assign(s.pts.size(), nullptr);
  for (std::size_t frame = 0; frame < s.pts.size(); ++frame) {
    if (!s.keyframe[frame]) continue;
    s.needed[frame] = true;
    const auto camera = static_cast<std::uint32_t>(s.camera_of_frame[frame]);
    const auto depths = s.landmark_depths(camera);
    if (depths.empty()) continue;
    s.windows[frame] = s.sources(frame, camera, depths[depths.size() / 2], kLearnedBaselines, companions,
                                 [](std::size_t) { return true; });
    for (const std::size_t other : s.windows[frame]) s.needed[other] = true;
  }
  s.learned = std::move(model);
  s.agreement = kLearnedAgreement;
}

void DenseCloudBuilder::use_dense_matcher(std::shared_ptr<DenseMatcher> matcher) {
  auto& s = *impl_;
  if (s.next != 0) throw std::logic_error("The dense matcher must be chosen before the first frame");
  if (!matcher) return;
  s.windows.assign(s.pts.size(), {});
  s.needed.assign(s.pts.size(), false);
  s.matcher_inputs.assign(s.pts.size(), nullptr);
  // The landmarks each solved camera sees (sorted track indices), for the partners' overlap.
  std::vector<std::vector<std::uint32_t>> seen(s.solve->cameras.size());
  for (std::size_t track = 0; track < s.solve->tracks.size(); ++track) {
    if (s.solve->tracks[track].state != SolvedTrackState::landmark) continue;
    for (const auto& observation : s.solve->tracks[track].observations) {
      if (observation.inlier && observation.camera < seen.size()) seen[observation.camera].push_back(std::uint32_t(track));
    }
  }
  for (std::size_t frame = 0; frame < s.pts.size(); ++frame) {
    if (!s.keyframe[frame]) continue;
    s.needed[frame] = true;
    const auto camera = static_cast<std::uint32_t>(s.camera_of_frame[frame]);
    const auto depths = s.landmark_depths(camera);
    if (depths.empty()) continue;
    s.windows[frame] = matcher_partners(*s.solve, s.camera_of_frame, frame, camera, depths[depths.size() / 2], seen);
    for (const std::size_t other : s.windows[frame]) s.needed[other] = true;
  }
  s.matcher = std::move(matcher);
}

bool DenseCloudBuilder::wants_color(std::size_t index) const noexcept {
  const auto& s = *impl_;
  if (s.learned || s.matcher) return index < s.needed.size() && s.needed[index];
  return index < s.keyframe.size() && s.keyframe[index];
}

bool DenseCloudBuilder::keyframe(std::size_t index) const noexcept {
  return index < impl_->keyframe.size() && impl_->keyframe[index];
}

void DenseCloudBuilder::add(DenseCloudFrame frame, std::stop_token stop) {
  auto& s = *impl_;
  if (s.next >= s.pts.size()) throw std::runtime_error("Dense Point Cloud received more frames than its range");
  if (!frame.luma || frame.luma->width != s.width || frame.luma->height != s.height ||
      frame.luma->bytes.size() != std::size_t(s.width) * s.height)
    throw std::runtime_error("Dense Point Cloud frame has the wrong size");
  const std::size_t index = s.next++;
  if (stop.stop_requested()) return;
  if (s.keyframe[index] && !frame.masked.empty()) s.keep_masked(index, frame.masked);

  if (s.learned || s.matcher) {
    // The model measures the keyframes once every frame is in: keep only what it reads.
    if (!s.needed[index]) return;
    if (frame.rgb.size() != std::size_t(s.width) * s.height * 3)
      throw std::runtime_error("Dense Point Cloud frame has no colour");
    if (s.matcher) {
      auto input = std::make_shared<DenseMatcherFrame>();
      input->rgb = resize_rgb(frame.rgb, s.width, s.height, kDenseMatcherSide, kDenseMatcherSide);
      s.matcher_inputs[index] = std::move(input);
    } else {
      s.inputs[index] = s.model_input(frame.rgb);
    }
    if (s.keyframe[index]) s.start_learned_surface(index, frame.rgb);
    return;
  }

  if (index > 0) {
    // The pair (index - 1, index), both directions at once.
    FlowPair flows;
    const OpticalFlowEstimateSettings estimate;
    WorkGroup group;
    group.run([&] { s.forward_estimator->estimate(*s.previous, *frame.luma, estimate, flows.forward); });
    group.run([&] { s.backward_estimator->estimate(*frame.luma, *s.previous, estimate, flows.backward); });
    group.wait();
    s.window.push_back(std::move(flows));
    if (s.window.size() > s.reach) {
      s.window.pop_front();
      ++s.window_begin;
    }

    // Every keyframe in flight follows its paths onto this frame; one that reached its end is measured.
    const auto& newest = s.window.back();
    for (auto& chain : s.chains) {
      s.advance(chain.xy, newest.forward, newest.backward);
      s.observe(chain, index);
    }
    for (auto chain = s.chains.begin(); chain != s.chains.end();) {
      if (index - chain->keyframe < s.reach) { ++chain; continue; }
      s.finish_chain(*chain);
      chain = s.chains.erase(chain);
    }
  }
  s.previous = frame.luma;
  // Kept for the direct matching once every frame is in.
  if (index % s.luma_step == 0 || s.keyframe[index]) s.lumas[index] = frame.luma;

  if (s.keyframe[index]) {
    if (frame.rgb.size() != std::size_t(s.width) * s.height * 3)
      throw std::runtime_error("Dense Point Cloud keyframe has no colour");
    s.start_chain(index, std::move(frame.rgb));
  }
}

DenseCloud DenseCloudBuilder::finish(std::stop_token stop) {
  auto& s = *impl_;
  for (auto& chain : s.chains) s.finish_chain(chain);
  s.chains.clear();
  s.fuse(stop);
  s.stats.points = s.points.size();
  DenseCloud cloud;
  cloud.points = std::move(s.points);
  cloud.stats = s.stats;
  s.cells.clear();
  return cloud;
}
}  // namespace vecto::core
