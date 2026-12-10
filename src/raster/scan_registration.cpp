#include "vecto/core/scan_registration.hpp"

#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/image_intent.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace vecto::core {
namespace {

constexpr int kPatchHalf = 32;     // template half-size at full resolution, in pixels
constexpr int kCoarseSearch = 6;   // largest search radius searched exhaustively
constexpr int kRefineSearch = 2;   // search around the upsampled best match on finer levels
constexpr int kMaximumLevels = 6;

ScanGray half_size(const ScanGray& image) {
  ScanGray result;
  result.width = std::max(1u, image.width / 2);
  result.height = std::max(1u, image.height / 2);
  result.values.resize(std::size_t(result.width) * result.height);
  for (std::uint32_t y = 0; y < result.height; ++y)
    for (std::uint32_t x = 0; x < result.width; ++x) {
      const auto at = [&](std::uint32_t px, std::uint32_t py) {
        return image.values[std::size_t(std::min(py, image.height - 1)) * image.width + std::min(px, image.width - 1)];
      };
      result.values[std::size_t(y) * result.width + x] =
          0.25F * (at(2 * x, 2 * y) + at(2 * x + 1, 2 * y) + at(2 * x, 2 * y + 1) + at(2 * x + 1, 2 * y + 1));
    }
  return result;
}

// Normalized cross-correlation of the reference window centred on pixel `r` with
// the target window centred on pixel `t`; nullopt when either leaves its image or
// the reference window is flat.
std::optional<double> correlation(const ScanGray& reference, int rx, int ry, const ScanGray& target, int tx, int ty,
                                  int half) {
  if (rx - half < 0 || ry - half < 0 || rx + half >= int(reference.width) || ry + half >= int(reference.height) ||
      tx - half < 0 || ty - half < 0 || tx + half >= int(target.width) || ty + half >= int(target.height))
    return std::nullopt;
  double sr{}, st{}, srr{}, stt{}, srt{};
  for (int dy = -half; dy <= half; ++dy) {
    const float* row_r = &reference.values[std::size_t(ry + dy) * reference.width + std::size_t(rx - half)];
    const float* row_t = &target.values[std::size_t(ty + dy) * target.width + std::size_t(tx - half)];
    for (int dx = 0; dx <= 2 * half; ++dx) {
      const double a = row_r[dx], b = row_t[dx];
      sr += a; st += b; srr += a * a; stt += b * b; srt += a * b;
    }
  }
  const double n = double(2 * half + 1) * double(2 * half + 1);
  const double vr = srr - sr * sr / n, vt = stt - st * st / n;
  if (vr <= 1e-6 * n) return std::nullopt;
  if (vt <= 1e-12) return 0.0;
  return (srt - sr * st / n) / std::sqrt(vr * vt);
}

}  // namespace

ScanGray scan_gray(const ImagePixels& pixels) {
  ScanGray gray;
  gray.width = pixels.width;
  gray.height = pixels.height;
  gray.values.resize(pixels.half_rgba.size());
  for (std::size_t i = 0; i < pixels.half_rgba.size(); ++i) {
    const auto& p = pixels.half_rgba[i];
    const float a = std::clamp(half_to_float(p[3]), 0.0F, 1.0F);
    const float luminance = 0.2126F * half_to_float(p[0]) + 0.7152F * half_to_float(p[1]) + 0.0722F * half_to_float(p[2]);
    gray.values[i] = std::clamp(luminance + 1.0F - a, 0.0F, 1.0F);
  }
  return gray;
}

std::optional<ScanMarkMatch> match_scan_mark(const ScanGray& reference, Point mark, const ScanGray& target,
                                             double radius) {
  if (!reference.width || !reference.height || !target.width || !target.height || !std::isfinite(radius) || radius < 1 ||
      !std::isfinite(mark.x) || !std::isfinite(mark.y))
    return std::nullopt;
  int levels = 0;
  while (levels + 1 < kMaximumLevels && radius / double(1 << levels) > kCoarseSearch) ++levels;
  std::vector<ScanGray> pyramid_r{reference}, pyramid_t{target};
  for (int level = 1; level <= levels; ++level) {
    pyramid_r.push_back(half_size(pyramid_r.back()));
    pyramid_t.push_back(half_size(pyramid_t.back()));
  }
  int dx = 0, dy = 0;
  double best = -2;
  for (int level = levels; level >= 0; --level) {
    const double scale = double(1 << level);
    const int rx = int(std::floor(mark.x / scale)), ry = int(std::floor(mark.y / scale));
    const auto& level_r = pyramid_r[std::size_t(level)];
    // Marks near the paper's edge (peg holes) keep a smaller patch inside the scan.
    const int margin = std::min({rx, ry, int(level_r.width) - 1 - rx, int(level_r.height) - 1 - ry});
    const int half = std::min(std::max(5, kPatchHalf >> level), margin);
    if (half < 3) return std::nullopt;
    const int search = level == levels ? int(std::ceil(radius / scale)) : kRefineSearch;
    const int cx = level == levels ? 0 : dx * 2, cy = level == levels ? 0 : dy * 2;
    best = -2;
    for (int sy = cy - search; sy <= cy + search; ++sy)
      for (int sx = cx - search; sx <= cx + search; ++sx) {
        if (double(sx) * scale * sx * scale + double(sy) * scale * sy * scale > (radius + scale) * (radius + scale)) continue;
        const auto score = correlation(pyramid_r[std::size_t(level)], rx, ry, pyramid_t[std::size_t(level)], rx + sx, ry + sy, half);
        if (score && *score > best) { best = *score; dx = sx; dy = sy; }
      }
    if (best < -1) return std::nullopt;
  }
  // Sub-pixel refinement: a parabola through the scores beside the best offset.
  const int rx = int(std::floor(mark.x)), ry = int(std::floor(mark.y));
  const int half = std::min({kPatchHalf, rx, ry, int(reference.width) - 1 - rx, int(reference.height) - 1 - ry});
  const auto score_at = [&](int sx, int sy) {
    return correlation(reference, rx, ry, target, rx + sx, ry + sy, half).value_or(best);
  };
  const auto vertex = [](double before, double centre, double after) {
    const double denominator = before - 2 * centre + after;
    return std::abs(denominator) < 1e-12 ? 0.0 : std::clamp(0.5 * (before - after) / denominator, -0.5, 0.5);
  };
  const double fx = vertex(score_at(dx - 1, dy), best, score_at(dx + 1, dy));
  const double fy = vertex(score_at(dx, dy - 1), best, score_at(dx, dy + 1));
  return ScanMarkMatch{{mark.x + dx + fx, mark.y + dy + fy}, best};
}

Point scan_pixel_to_local(Point pixel, double width, double height, double pixel_width, double pixel_height) noexcept {
  return {(pixel.x / pixel_width - 0.5) * width, (pixel.y / pixel_height - 0.5) * height};
}

Point scan_local_to_pixel(Point local, double width, double height, double pixel_width, double pixel_height) noexcept {
  return {(local.x / width + 0.5) * pixel_width, (local.y / height + 0.5) * pixel_height};
}

std::optional<TransformIntent> registered_scan_transform(const TransformIntent& reference,
                                                         const std::array<Point, 2>& reference_marks,
                                                         const TransformIntent& current,
                                                         const std::array<Point, 2>& current_marks) {
  if (current.affine) return std::nullopt;
  const auto placed = [](const TransformIntent& transform, const std::array<Point, 2>& marks) {
    const auto matrix = affine_from(transform);
    return std::array{transform_point(matrix, marks[0]), transform_point(matrix, marks[1])};
  };
  const auto angle = [](const std::array<Point, 2>& points) {
    return std::atan2(points[1].y - points[0].y, points[1].x - points[0].x);
  };
  const auto length = [](const std::array<Point, 2>& points) {
    return std::hypot(points[1].x - points[0].x, points[1].y - points[0].y);
  };
  const auto goal = placed(reference, reference_marks);
  if (length(goal) < 1e-9 || length(placed(current, current_marks)) < 1e-9) return std::nullopt;
  const double turn = std::remainder(angle(goal) - angle(placed(current, current_marks)), 2 * std::numbers::pi);
  // Rotation's sign convention belongs to affine_from: keep the direction that aligns.
  std::optional<TransformIntent> result;
  double residual = 1e9;
  for (const double sign : {1.0, -1.0}) {
    auto candidate = current;
    candidate.rotation += sign * turn * 180 / std::numbers::pi;
    const double miss = std::abs(std::remainder(angle(goal) - angle(placed(candidate, current_marks)), 2 * std::numbers::pi));
    if (miss < residual) { residual = miss; result = candidate; }
  }
  const auto moved = placed(*result, current_marks);
  result->position.x += 0.5 * (goal[0].x + goal[1].x - moved[0].x - moved[1].x);
  result->position.y += 0.5 * (goal[0].y + goal[1].y - moved[0].y - moved[1].y);
  return result;
}

}  // namespace vecto::core
