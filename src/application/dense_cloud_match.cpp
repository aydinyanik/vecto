#include "dense_cloud_match.hpp"

#include "vecto/core/camera_solve.hpp"
#include "vecto/core/tracking_lens.hpp"
#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

namespace vecto::core {
namespace {
constexpr int kPatch = 2;                 // patch samples each way from the pixel
constexpr int kPatchStride = 2;           // analysis pixels between patch samples
constexpr int kPatchSamples = (2 * kPatch + 1) * (2 * kPatch + 1);
constexpr std::size_t kDepths = 64;       // depths tried, even in inverse depth
constexpr int kFine = 4;                  // refinement steps each way inside one depth step
constexpr std::size_t kMaxSources = 8;
constexpr float kMinScore = .75f;         // the two best frames' mean correlation at the chosen depth
constexpr float kMinLead = .05f;          // over the best depth elsewhere: the match must be unambiguous
constexpr float kSupportScore = .6f;      // a frame counts as seeing the point from this correlation
constexpr float kMinTexture = 2.5f;       // patch deviation (of 255) below which nothing can be matched
// Whether a pixel has anything of its own to match is judged on the patch samples about as bright
// as the pixel itself (a Gaussian weight, 1/e at this difference): a flat pixel beside an edge has
// only the edge to match, which belongs to another surface. The comparison itself uses the whole
// patch: weighting it as well left too little to compare (city walk: 654,000 instead of 1,043,000
// matched pixels at 20 levels).
constexpr float kSimilar = 10.f;
constexpr double kPi = 3.14159265358979323846;

using Vec3 = std::array<double, 3>;

Vec3 operator-(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
double dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
double length(const Vec3& a) { return std::sqrt(dot(a, a)); }

// Row-major rotation applied (world -> camera) and the other way (camera -> world).
Vec3 to_camera(const std::array<double, 9>& r, const Vec3& v) {
  return {r[0] * v[0] + r[1] * v[1] + r[2] * v[2], r[3] * v[0] + r[4] * v[1] + r[5] * v[2], r[6] * v[0] + r[7] * v[1] + r[8] * v[2]};
}
Vec3 to_world(const std::array<double, 9>& r, const Vec3& v) {
  return {r[0] * v[0] + r[3] * v[1] + r[6] * v[2], r[1] * v[0] + r[4] * v[1] + r[7] * v[2], r[2] * v[0] + r[5] * v[1] + r[8] * v[2]};
}

// One grid node of the keyframe: its viewing ray (world, unit) and that ray's share along the
// keyframe's optical axis, which turns a depth into a distance along the ray.
struct Node final {
  Vec3 ray{};
  double along{};
  bool valid{};
};

struct View final {
  const OpticalFlowLuma* luma{};
  std::array<double, 9> rotation{};
  Vec3 center{};
  Vec3 offset{};  // the keyframe's centre in this view's camera
};

// The keyframe's patch around a pixel, with what a correlation needs of it.
struct Patch final {
  float values[kPatchSamples]{};
  float mean{}, norm{};
};

// The pixel's own texture: the deviation of the patch samples that look like it (the centre sample).
float own_texture(const float (&values)[kPatchSamples]) {
  const float own = values[kPatchSamples / 2];
  float weights[kPatchSamples];
  float total{}, weighted{};
  for (int k = 0; k < kPatchSamples; ++k) {
    const float apart = (values[k] - own) / kSimilar;
    weights[k] = std::exp(-apart * apart);
    total += weights[k];
    weighted += weights[k] * values[k];
  }
  const float like = weighted / total;
  float own_squares{};
  for (int k = 0; k < kPatchSamples; ++k) own_squares += weights[k] * (values[k] - like) * (values[k] - like);
  return std::sqrt(own_squares / total);
}

// The patch around analysis pixel (x, y), or false where it would leave the image.
bool read_patch(const OpticalFlowLuma& luma, std::uint32_t x, std::uint32_t y, float (&values)[kPatchSamples]) {
  const int reach = kPatch * kPatchStride;
  if (int(x) < reach || int(y) < reach || x + reach >= luma.width || y + reach >= luma.height) return false;
  int index{};
  for (int j = -kPatch; j <= kPatch; ++j) {
    for (int i = -kPatch; i <= kPatch; ++i) {
      values[index++] = float(luma.bytes[std::size_t(int(y) + j * kPatchStride) * luma.width + std::size_t(int(x) + i * kPatchStride)]);
    }
  }
  return true;
}

struct Matcher final {
  const DenseMatchRequest& request;
  const TrackingLens& lens;
  std::vector<View> views;
  std::vector<Node> nodes;
  Vec3 center{};
  double inverse_near{}, inverse_far{};

  [[nodiscard]] const Node& node(std::int64_t column, std::int64_t row) const {
    return nodes[std::size_t(row) * request.columns + std::size_t(column)];
  }

  [[nodiscard]] bool reference(std::uint32_t x, std::uint32_t y, Patch& patch) const {
    if (!read_patch(*request.luma, x, y, patch.values)) return false;
    if (own_texture(patch.values) < kMinTexture) return false;

    float sum{};
    for (const float value : patch.values) sum += value;
    patch.mean = sum / float(kPatchSamples);
    float squares{};
    for (const float value : patch.values) squares += (value - patch.mean) * (value - patch.mean);
    patch.norm = std::sqrt(squares);
    return patch.norm > 0;
  }

  // Where a camera-space point of `view` falls, in analysis pixel indices (lens applied).
  [[nodiscard]] bool project(const Vec3& camera, double& x, double& y, double& shift_x, double& shift_y) const {
    if (!(camera[2] > 1e-9)) return false;
    const Point ideal{lens.center.x + lens.focal * camera[0] / camera[2], lens.center.y + lens.focal * camera[1] / camera[2]};
    const Point raw = tracking_lens_distort(lens, ideal);
    shift_x = raw.x - ideal.x;
    shift_y = raw.y - ideal.y;
    x = raw.x / request.scale_x - .5;
    y = raw.y / request.scale_y - .5;
    return true;
  }

  // Correlation of the keyframe's patch with `view` for a point `distance` along the node's ray.
  // The patch is laid out as a small surface facing the keyframe: the neighbouring nodes' rays at
  // the same depth give how one keyframe pixel moves in the view. Below -1: not visible there.
  [[nodiscard]] float correlate(const View& view, const Patch& patch, const Node& at, const Node& right, double right_sign,
      const Node& below, double below_sign, double distance) const {
    const auto camera_of = [&](const Node& other) {
      const double reach = distance * at.along / other.along;
      const Vec3 turned = to_camera(view.rotation, other.ray);
      return Vec3{view.offset[0] + reach * turned[0], view.offset[1] + reach * turned[1], view.offset[2] + reach * turned[2]};
    };
    double x{}, y{}, shift_x{}, shift_y{};
    if (!project(camera_of(at), x, y, shift_x, shift_y)) return -2.f;
    const auto& luma = *view.luma;
    if (x < 1 || y < 1 || x > double(luma.width) - 2 || y > double(luma.height) - 2) return -2.f;

    // The neighbours share the centre's lens shift: distortion barely changes over a few pixels.
    const auto neighbour = [&](const Node& other, double& nx, double& ny) {
      const Vec3 camera = camera_of(other);
      if (!(camera[2] > 1e-9)) return false;
      nx = (lens.center.x + lens.focal * camera[0] / camera[2] + shift_x) / request.scale_x - .5;
      ny = (lens.center.y + lens.focal * camera[1] / camera[2] + shift_y) / request.scale_y - .5;
      return true;
    };
    double rx{}, ry{}, bx{}, by{};
    if (!neighbour(right, rx, ry) || !neighbour(below, bx, by)) return -2.f;
    const double step = double(request.step);
    const double ex_x = right_sign * (rx - x) / step, ex_y = right_sign * (ry - y) / step;
    const double ey_x = below_sign * (bx - x) / step, ey_y = below_sign * (by - y) / step;

    float samples[kPatchSamples];
    float sum{};
    int index{};
    const double limit_x = double(luma.width) - 1.001, limit_y = double(luma.height) - 1.001;
    for (int j = -kPatch; j <= kPatch; ++j) {
      for (int i = -kPatch; i <= kPatch; ++i) {
        const double px = x + double(i * kPatchStride) * ex_x + double(j * kPatchStride) * ey_x;
        const double py = y + double(i * kPatchStride) * ex_y + double(j * kPatchStride) * ey_y;
        if (px < 0 || py < 0 || px > limit_x || py > limit_y) return -2.f;
        const auto x0 = static_cast<std::size_t>(px), y0 = static_cast<std::size_t>(py);
        const float tx = float(px - double(x0)), ty = float(py - double(y0));
        const auto* row = luma.bytes.data() + y0 * luma.width + x0;
        const float top = float(row[0]) + (float(row[1]) - float(row[0])) * tx;
        const float bottom = float(row[luma.width]) + (float(row[luma.width + 1]) - float(row[luma.width])) * tx;
        const float value = top + (bottom - top) * ty;
        samples[index++] = value;
        sum += value;
      }
    }
    const float mean = sum / float(kPatchSamples);
    float squares{}, product{};
    for (int k = 0; k < kPatchSamples; ++k) {
      const float deviation = samples[k] - mean;
      squares += deviation * deviation;
      product += deviation * (patch.values[k] - patch.mean);
    }
    if (!(squares > 1e-3f)) return -2.f;
    return product / (std::sqrt(squares) * patch.norm);
  }

  // The mean of the two best frames at one depth (occluded and out-of-frame views drop out);
  // below -1 without two frames that see the point. `scores` receives every frame's correlation.
  [[nodiscard]] float score(const Patch& patch, const Node& at, const Node& right, double right_sign, const Node& below,
      double below_sign, double distance, float* scores) const {
    float best = -2, second = -2;
    for (std::size_t v = 0; v < views.size(); ++v) {
      const float value = correlate(views[v], patch, at, right, right_sign, below, below_sign, distance);
      if (scores) scores[v] = value;
      if (value > best) {
        second = best;
        best = value;
      } else if (value > second) {
        second = value;
      }
    }
    return second > -1.5f ? .5f * (best + second) : -2.f;
  }

  [[nodiscard]] DenseMatch match(std::uint32_t column, std::uint32_t row) const {
    DenseMatch result;
    const Node& at = node(column, row);
    if (!at.valid) return result;
    // The neighbours that say how a pixel step moves: the next node, or the previous at the edge.
    const bool last_column = column + 1 >= request.columns, last_row = row + 1 >= request.rows;
    const Node& right = node(last_column ? std::int64_t(column) - 1 : std::int64_t(column) + 1, row);
    const Node& below = node(column, last_row ? std::int64_t(row) - 1 : std::int64_t(row) + 1);
    if (!right.valid || !below.valid) return result;
    const double right_sign = last_column ? -1 : 1, below_sign = last_row ? -1 : 1;

    Patch patch;
    const std::uint32_t x = request.step + column * request.step, y = request.step + row * request.step;
    if (!reference(x, y, patch)) return result;

    const double inverse_step = (inverse_near - inverse_far) / double(kDepths - 1);
    const auto distance_at = [&](double inverse_depth) { return 1 / (inverse_depth * at.along); };
    float coarse[kDepths];
    std::size_t best{};
    for (std::size_t i = 0; i < kDepths; ++i) {
      coarse[i] = score(patch, at, right, right_sign, below, below_sign, distance_at(inverse_far + inverse_step * double(i)), nullptr);
      if (coarse[i] > coarse[best]) best = i;
    }
    if (coarse[best] < kMinScore) return result;
    // The best depth at an end of the range means the surface lies beyond it (the sky: no depth).
    if (best == 0 || best + 1 == kDepths) return result;
    // A repeating or plain surface matches at several depths: only a clear winner is a measurement.
    float elsewhere = -2;
    for (std::size_t i = 0; i < kDepths; ++i) {
      const std::size_t apart = i > best ? i - best : best - i;
      if (apart > 2) elsewhere = std::max(elsewhere, coarse[i]);
    }
    if (coarse[best] - elsewhere < kMinLead) return result;

    double inverse_depth = inverse_far + inverse_step * double(best);
    float refined = coarse[best];
    for (int k = -kFine; k <= kFine; ++k) {
      if (k == 0) continue;
      const double candidate = inverse_far + inverse_step * (double(best) + double(k) / double(kFine + 1));
      if (!(candidate > 0)) continue;
      const float value = score(patch, at, right, right_sign, below, below_sign, distance_at(candidate), nullptr);
      if (value > refined) {
        refined = value;
        inverse_depth = candidate;
      }
    }

    const double distance = distance_at(inverse_depth);
    float scores[kMaxSources];
    (void)score(patch, at, right, right_sign, below, below_sign, distance, scores);
    const Vec3 point{center[0] + distance * at.ray[0], center[1] + distance * at.ray[1], center[2] + distance * at.ray[2]};
    const Vec3 own = center - point;
    double widest{};
    std::size_t seen{};
    for (std::size_t v = 0; v < views.size(); ++v) {
      if (scores[v] < kSupportScore) continue;
      ++seen;
      const Vec3 other = views[v].center - point;
      const double cosine = dot(own, other) / (length(own) * length(other));
      widest = std::max(widest, std::acos(std::clamp(cosine, -1., 1.)));
    }
    const double angle = widest * 180 / kPi;
    if (seen < 2 || !(angle >= request.min_angle)) return result;

    result.position = {float(point[0]), float(point[1]), float(point[2])};
    result.depth = float(1 / inverse_depth);
    result.angle = float(angle);
    return result;
  }
};
}  // namespace

bool dense_pixel_textured(const OpticalFlowLuma& luma, std::uint32_t x, std::uint32_t y) {
  float values[kPatchSamples];
  return read_patch(luma, x, y, values) && own_texture(values) >= kMinTexture;
}

std::vector<DenseMatch> match_keyframe(const DenseMatchRequest& request) {
  std::vector<DenseMatch> matches(std::size_t(request.columns) * request.rows);
  const bool usable = request.solve && request.luma && request.sources.size() >= 2 && request.sources.size() <= kMaxSources &&
      request.near > 0 && request.far > request.near && request.columns > 1 && request.rows > 1;
  if (!usable) return matches;

  const auto& solve = *request.solve;
  Matcher matcher{request, solve.lens, {}, {}, {}, 1 / request.near, 1 / request.far};
  const auto& keyframe = solve.cameras[request.camera];
  const auto rotation = solved_rotation_matrix(keyframe.rotation);
  matcher.center = keyframe.center;
  for (const auto& source : request.sources) {
    const auto& camera = solve.cameras[source.camera];
    View view;
    view.luma = source.luma.get();
    view.rotation = solved_rotation_matrix(camera.rotation);
    view.center = camera.center;
    view.offset = to_camera(view.rotation, keyframe.center - camera.center);
    matcher.views.push_back(view);
  }

  matcher.nodes.resize(matches.size());
  for (std::uint32_t row = 0; row < request.rows; ++row) {
    for (std::uint32_t column = 0; column < request.columns; ++column) {
      const double x = double(request.step + column * request.step), y = double(request.step + row * request.step);
      const auto ideal = tracking_lens_undistort(solve.lens, {(x + .5) * request.scale_x, (y + .5) * request.scale_y});
      if (!ideal) continue;
      Vec3 direction{(ideal->x - solve.lens.center.x) / solve.lens.focal, (ideal->y - solve.lens.center.y) / solve.lens.focal, 1};
      const double norm = length(direction);
      auto& node = matcher.nodes[std::size_t(row) * request.columns + column];
      node.along = 1 / norm;
      node.ray = to_world(rotation, {direction[0] / norm, direction[1] / norm, direction[2] / norm});
      node.valid = true;
    }
  }

  parallel_work(request.rows, matches.size() * 4096, [&](std::size_t row) {
    for (std::uint32_t column = 0; column < request.columns; ++column) {
      matches[row * request.columns + column] = matcher.match(column, static_cast<std::uint32_t>(row));
    }
  });
  return matches;
}
}  // namespace vecto::core
