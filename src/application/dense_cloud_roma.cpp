#include "dense_cloud_roma.hpp"

#include "vecto/core/camera_solve.hpp"
#include "vecto/core/tracking_lens.hpp"
#include "vecto/core/work_pool.hpp"
#include "vecto/platform/environment.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <limits>
#include <optional>
#include <string>

namespace vecto::core {
namespace {
using Vec3 = std::array<double, 3>;

constexpr double kPi = 3.14159265358979323846;
// Thresholds of the prototype that measured the dune shot at 0.3-0.5 % against the solve's landmarks
// (out/tracker-bench/roma, 2026-11-29).
constexpr float kMinOverlap = .8f;       // the matcher's certainty that the pixel is seen in both frames
constexpr double kCyclePx = 1.5;         // the reverse match returns within this, source px
constexpr double kMaxSigmaPx = 2;        // the match's predicted 1-sigma uncertainty, source px
constexpr double kReprojectionPx = 2;    // the point reprojects within this (or the solve's own p95) into both frames, px
constexpr double kAgreement = .02;       // partners' depths agree within this share
constexpr std::size_t kMinAgreeing = 2;  // estimates a measured pixel needs

Vec3 operator-(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 operator+(const Vec3& a, const Vec3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 operator*(double s, const Vec3& a) { return {s * a[0], s * a[1], s * a[2]}; }
double dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// Row-major world -> camera rotation applied the other way (camera -> world).
Vec3 to_world(const std::array<double, 9>& r, const Vec3& v) {
  return {r[0] * v[0] + r[3] * v[1] + r[6] * v[2],
          r[1] * v[0] + r[4] * v[1] + r[7] * v[2],
          r[2] * v[0] + r[5] * v[1] + r[8] * v[2]};
}

// A field of `channels` values per grid cell, bilinear at a normalised position (cell centres at
// (i + 0.5) / side), clamped at the border.
void sample(const std::vector<float>& field, std::size_t channels, double u, double v, float* out) {
  constexpr double side = kDenseMatcherSide;
  const double x = std::clamp((u + 1) * side / 2 - .5, 0., side - 1);
  const double y = std::clamp((v + 1) * side / 2 - .5, 0., side - 1);
  const auto x0 = static_cast<std::size_t>(x), y0 = static_cast<std::size_t>(y);
  const auto x1 = std::min<std::size_t>(x0 + 1, kDenseMatcherSide - 1);
  const auto y1 = std::min<std::size_t>(y0 + 1, kDenseMatcherSide - 1);
  const double tx = x - double(x0), ty = y - double(y0);
  for (std::size_t c = 0; c < channels; ++c) {
    const auto at = [&](std::size_t px, std::size_t py) { return double(field[(py * kDenseMatcherSide + px) * channels + c]); };
    const double top = at(x0, y0) + (at(x1, y0) - at(x0, y0)) * tx;
    const double bottom = at(x0, y1) + (at(x1, y1) - at(x0, y1)) * tx;
    out[c] = static_cast<float>(top + (bottom - top) * ty);
  }
}

struct Estimate final {
  float depth{};   // along the keyframe's axis
  float weight{};  // 1 / sigma^2
  float angle{};   // degrees
};
}  // namespace

std::vector<std::size_t> matcher_partners(const CameraSolve& solve, const std::vector<std::int32_t>& camera_of_frame,
    std::size_t frame, std::uint32_t camera, double typical, const std::vector<std::vector<std::uint32_t>>& seen) {
  constexpr double kShared = .5;
  constexpr double kBaselines[] = {.08, .13};
  const auto& own = seen[camera];
  if (own.empty()) return {};
  const auto shares = [&](std::size_t other) {
    if (camera_of_frame[other] < 0) return false;
    const auto& theirs = seen[std::size_t(camera_of_frame[other])];
    std::size_t common{};
    for (std::size_t i = 0, j = 0; i < own.size() && j < theirs.size();) {
      if (own[i] < theirs[j]) {
        ++i;
      } else if (theirs[j] < own[i]) {
        ++j;
      } else {
        ++common;
        ++i;
        ++j;
      }
    }
    return double(common) >= kShared * double(own.size());
  };
  const auto& centre = solve.cameras[camera].center;
  std::vector<std::size_t> chosen;
  const auto nearest = [&](double wanted, int way) {
    std::optional<std::size_t> best;
    double off = std::numeric_limits<double>::max();
    for (std::size_t other = 0; other < camera_of_frame.size(); ++other) {
      if (other == frame || (way < 0 && other > frame) || (way > 0 && other < frame)) continue;
      if (std::find(chosen.begin(), chosen.end(), other) != chosen.end() || !shares(other)) continue;
      const auto& at = solve.cameras[std::size_t(camera_of_frame[other])].center;
      const double travelled = std::sqrt(dot(at - centre, at - centre));
      if (std::abs(travelled - wanted) < off) {
        off = std::abs(travelled - wanted);
        best = other;
      }
    }
    if (best) chosen.push_back(*best);
  };
  nearest(kBaselines[0] * typical, -1);
  nearest(kBaselines[0] * typical, 1);
  nearest(kBaselines[1] * typical, 0);
  return chosen;
}

std::vector<std::uint8_t> resize_rgb(const std::vector<std::uint8_t>& rgb, std::uint32_t width, std::uint32_t height,
                                     std::uint32_t target_width, std::uint32_t target_height) {
  std::vector<std::uint8_t> out(std::size_t(target_width) * target_height * 3);
  const double fx = double(width) / target_width, fy = double(height) / target_height;
  parallel_work(target_height, out.size() * 4, [&](std::size_t row) {
    const double y = std::clamp((double(row) + .5) * fy - .5, 0., double(height - 1));
    const auto y0 = static_cast<std::size_t>(y);
    const auto y1 = std::min<std::size_t>(y0 + 1, height - 1);
    const double ty = y - double(y0);
    for (std::uint32_t column = 0; column < target_width; ++column) {
      const double x = std::clamp((double(column) + .5) * fx - .5, 0., double(width - 1));
      const auto x0 = static_cast<std::size_t>(x);
      const auto x1 = std::min<std::size_t>(x0 + 1, width - 1);
      const double tx = x - double(x0);
      for (std::size_t channel = 0; channel < 3; ++channel) {
        const auto at = [&](std::size_t px, std::size_t py) { return double(rgb[(py * width + px) * 3 + channel]); };
        const double top = at(x0, y0) + (at(x1, y0) - at(x0, y0)) * tx;
        const double bottom = at(x0, y1) + (at(x1, y1) - at(x0, y1)) * tx;
        out[(row * target_width + column) * 3 + channel] = static_cast<std::uint8_t>(std::lround(top + (bottom - top) * ty));
      }
    }
  });
  return out;
}

MatchedDepth measure_matched_keyframe(const MatchedDepthRequest& request, DenseMatcher& matcher) {
  MatchedDepth result;
  const std::size_t count = std::size_t(request.columns) * request.rows;
  result.nodes.resize(count);
  if (request.partners.size() < kMinAgreeing) return result;
  const auto& solve = *request.solve;
  const auto& lens = solve.lens;
  const auto& keyframe = solve.cameras[request.camera];
  const auto rotation = solved_rotation_matrix(keyframe.rotation);
  const double width = request.source_width, height = request.source_height;
  const double cell_x = width / kDenseMatcherSide, cell_y = height / kDenseMatcherSide;
  const double min_cosine = std::cos(request.min_angle * kPi / 180);
  // The solve's own cameras miss their landmarks by its p95 error; a match cannot be held to less.
  const double reprojection_px = std::max(kReprojectionPx, double(solve.diagnostics.p95));

  // The keyframe's ray (camera space, z = 1) per node; none where the lens cannot undistort it.
  std::vector<std::optional<Vec3>> rays(count);
  std::vector<std::array<double, 2>> raws(count);
  for (std::uint32_t row = 0; row < request.rows; ++row) {
    for (std::uint32_t column = 0; column < request.columns; ++column) {
      const std::size_t index = std::size_t(row) * request.columns + column;
      const Point raw{(double(request.step + column * request.step) + .5) * request.scale_x,
                      (double(request.step + row * request.step) + .5) * request.scale_y};
      raws[index] = {raw.x, raw.y};
      if (const auto ideal = tracking_lens_undistort(lens, raw)) {
        rays[index] = Vec3{(ideal->x - lens.center.x) / lens.focal, (ideal->y - lens.center.y) / lens.focal, 1};
      }
    }
  }

  std::vector<std::vector<Estimate>> estimates(count);
  // Matches each test removed (overlap, cycle, sigma, angle, reprojection, then pixels without
  // agreeing partners), for the trace (VECTO_DENSE_CLOUD_TRACE).
  std::array<std::atomic<std::size_t>, 6> rejected{};
  std::atomic<std::size_t> kept{};
  for (const auto& partner : request.partners) {
    const auto field = matcher.match(*request.frame, *partner.frame);
    if (field.warp_ab.size() != kDenseMatcherCells * 2 || field.warp_ba.size() != kDenseMatcherCells * 2 ||
        field.overlap_ab.size() != kDenseMatcherCells || field.precision_ab.size() != kDenseMatcherCells * 3) {
      continue;
    }
    ++result.pairs;
    const auto& other = solve.cameras[partner.camera];
    const auto other_rotation = solved_rotation_matrix(other.rotation);
    std::vector<std::optional<Estimate>> found(count);
    parallel_work(request.rows, count * 64, [&](std::size_t row) {
      for (std::uint32_t column = 0; column < request.columns; ++column) {
        const std::size_t index = row * request.columns + column;
        if (!rays[index]) continue;
        const double u = raws[index][0] / width * 2 - 1, v = raws[index][1] / height * 2 - 1;
        float overlap{}, warp[2]{}, back[2]{}, precision[3]{};
        sample(field.overlap_ab, 1, u, v, &overlap);
        if (!(overlap > kMinOverlap)) {
          ++rejected[0];
          continue;
        }
        sample(field.warp_ab, 2, u, v, warp);
        const double edge = 1 - 1. / kDenseMatcherSide;
        if (!(std::abs(warp[0]) < edge) || !(std::abs(warp[1]) < edge)) continue;
        // The reverse match must return to the pixel.
        sample(field.warp_ba, 2, warp[0], warp[1], back);
        const double cycle = std::hypot((back[0] - u) * width / 2, (back[1] - v) * height / 2);
        if (!(cycle < kCyclePx)) {
          ++rejected[1];
          continue;
        }
        // The precision (grid px) in source px; the largest 1-sigma of the match.
        sample(field.precision_ab, 3, u, v, precision);
        const double p00 = precision[0] / (cell_x * cell_x), p10 = precision[1] / (cell_x * cell_y);
        const double p11 = precision[2] / (cell_y * cell_y);
        const double trace = p00 + p11, determinant = p00 * p11 - p10 * p10;
        const double smallest = trace / 2 - std::sqrt(std::max(trace * trace / 4 - determinant, 0.));
        const double sigma = 1 / std::sqrt(std::max(smallest, 1e-12));
        if (!(sigma < kMaxSigmaPx)) {
          ++rejected[2];
          continue;
        }

        const Point raw_b{(double(warp[0]) + 1) / 2 * width, (double(warp[1]) + 1) / 2 * height};
        const auto ideal_b = tracking_lens_undistort(lens, raw_b);
        if (!ideal_b) continue;
        const Vec3 dir_a = to_world(rotation, *rays[index]);
        const Vec3 dir_b = to_world(other_rotation, {(ideal_b->x - lens.center.x) / lens.focal, (ideal_b->y - lens.center.y) / lens.focal, 1});
        // The midpoint of the two rays' closest approach.
        const Vec3 between = keyframe.center - other.center;
        const double a = dot(dir_a, dir_a), b = dot(dir_a, dir_b), c = dot(dir_b, dir_b);
        const double d = dot(dir_a, between), e = dot(dir_b, between);
        const double denominator = a * c - b * b;
        if (!(std::abs(denominator) > 1e-12)) continue;
        const double s = (b * e - c * d) / denominator, t = (a * e - b * d) / denominator;
        if (!(s > 0) || !(t > 0)) continue;
        const Vec3 point = .5 * ((keyframe.center + s * dir_a) + (other.center + t * dir_b));
        const double cosine = b / std::sqrt(a * c);
        if (!(cosine <= min_cosine)) {
          ++rejected[3];
          continue;
        }
        const auto seen_a = solved_project(keyframe, lens, point);
        const auto seen_b = solved_project(other, lens, point);
        if (!seen_a || !seen_b) continue;
        const double error_a = std::hypot(seen_a->x - raws[index][0], seen_a->y - raws[index][1]);
        const double error_b = std::hypot(seen_b->x - raw_b.x, seen_b->y - raw_b.y);
        if (!(std::max(error_a, error_b) <= reprojection_px)) {
          ++rejected[4];
          continue;
        }
        const double depth = dot({rotation[6], rotation[7], rotation[8]}, point - keyframe.center);
        if (!(depth > 0)) continue;
        ++kept;
        found[index] = Estimate{float(depth), float(1 / (sigma * sigma)), float(std::acos(std::clamp(cosine, -1., 1.)) * 180 / kPi)};
      }
    });
    for (std::size_t i = 0; i < count; ++i) {
      if (found[i]) estimates[i].push_back(*found[i]);
    }
  }

  // Fusion: the estimates within kAgreement of their median, averaged by precision.
  parallel_work(request.rows, count * 16, [&](std::size_t row) {
    for (std::uint32_t column = 0; column < request.columns; ++column) {
      const std::size_t index = row * request.columns + column;
      auto list = estimates[index];
      if (list.size() < kMinAgreeing) continue;
      std::sort(list.begin(), list.end(), [](const Estimate& x, const Estimate& y) { return x.depth < y.depth; });
      const float median = list[list.size() / 2].depth;
      double sum{}, weights{};
      float widest{};
      std::size_t agreeing{};
      for (const auto& estimate : list) {
        if (std::abs(estimate.depth - median) > float(kAgreement) * median) continue;
        sum += double(estimate.weight) * estimate.depth;
        weights += estimate.weight;
        widest = std::max(widest, estimate.angle);
        ++agreeing;
      }
      if (agreeing < kMinAgreeing || !(weights > 0)) {
        ++rejected[5];
        continue;
      }
      const double depth = sum / weights;
      const Vec3 offset = to_world(rotation, depth * *rays[index]);
      auto& node = result.nodes[index];
      node.position = {float(keyframe.center[0] + offset[0]), float(keyframe.center[1] + offset[1]), float(keyframe.center[2] + offset[2])};
      node.depth = static_cast<float>(depth);
      node.angle = widest;
    }
  });
  if (vecto::platform::environment_set("VECTO_DENSE_CLOUD_TRACE")) {
    std::size_t measured{};
    for (const auto& node : result.nodes) measured += node.depth > 0;
    std::string partners;
    for (const auto& partner : request.partners) partners += " " + std::to_string(partner.camera);
    std::fprintf(stderr, "dense cloud matcher: camera %u partners%s\n", request.camera, partners.c_str());
    std::fprintf(stderr,
                 "dense cloud matcher: camera %u, %zu pairs, kept %zu matches; removed overlap %zu, cycle %zu, sigma %zu, "
                 "angle %zu, reprojection %zu; %zu pixels without agreeing partners, %zu measured of %zu\n",
                 request.camera, result.pairs, kept.load(), rejected[0].load(), rejected[1].load(), rejected[2].load(),
                 rejected[3].load(), rejected[4].load(), rejected[5].load(), measured, count);
  }
  return result;
}
}  // namespace vecto::core
