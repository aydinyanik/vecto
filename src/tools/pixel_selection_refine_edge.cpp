#include "vecto/core/pixel_selection_refine_edge.hpp"

#include "pixel_selection_distance.hpp"
#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace vecto::core {
namespace {

std::size_t area(PixelRect r) { return std::size_t(r.width) * std::size_t(r.height); }

PixelRect widened(PixelRect r, int n) { return {r.x - n, r.y - n, r.width + 2 * n, r.height + 2 * n}; }

PixelRect intersected(PixelRect a, PixelRect b) {
  const int x0 = std::max(a.x, b.x), y0 = std::max(a.y, b.y);
  const int x1 = std::min(a.x + a.width, b.x + b.width), y1 = std::min(a.y + a.height, b.y + b.height);
  return x1 > x0 && y1 > y0 ? PixelRect{x0, y0, x1 - x0, y1 - y0} : PixelRect{};
}

// Smart Radius keeps the band wide only along soft edges (hair, fur, blur) and
// narrow along hard ones. An edge is soft where the selected pixels near it are
// much more textured than the selection's band usually is: between hair strands
// the background shows through, while skin, cloth or a shoe stay smooth. Only
// selected pixels count, so a patterned background never makes an edge soft.
constexpr double kSmartTexture = 0.02;  // floor: luminance standard deviation over 5x5 pixels
constexpr double kSmartSoftness = 2.0;  // soft = this many times the band's median texture
double smart_core(double radius) { return std::clamp(radius / 4, 2.0, 6.0); }

// Luminance standard deviation over a 5x5 window of straight sRGB bytes.
std::vector<float> local_texture(PixelRect rect, std::span<const std::uint8_t> rgba, std::stop_token stop) {
  const auto n = area(rect);
  std::vector<float> mean(n), square(n);
  for (std::size_t i = 0; i < n; ++i) {
    const auto* p = rgba.data() + i * 4;
    const float luma = (0.2126F * p[0] + 0.7152F * p[1] + 0.0722F * p[2]) / 255.F * (p[3] / 255.F);
    mean[i] = luma;
    square[i] = luma * luma;
  }
  // Windows clipped by the region's edge average only the pixels they hold.
  std::vector<float> count(n, 1.F);
  detail::box_blur(mean, rect.width, rect.height, 2, 1, stop);
  detail::box_blur(square, rect.width, rect.height, 2, 1, stop);
  detail::box_blur(count, rect.width, rect.height, 2, 1, stop);
  for (std::size_t i = 0; i < n; ++i) {
    const float m = mean[i] / count[i], q = square[i] / count[i];
    mean[i] = std::sqrt(std::max(0.F, q - m * m));
  }
  return mean;
}

// Per pixel, the mean texture of the selected pixels within `radius`, and the
// threshold above which that counts as a soft edge for this selection.
struct EdgeSoftness final {
  std::vector<float> softness;
  float threshold{};
};

EdgeSoftness edge_softness(PixelRect rect, const std::vector<std::uint8_t>& inside, const std::vector<float>& to_outside,
                           double radius, std::span<const std::uint8_t> rgba, std::stop_token stop) {
  const auto n = area(rect);
  auto texture = local_texture(rect, rgba, stop);
  // The median texture of the selected pixels in the band.
  constexpr int kBins = 1024;
  constexpr float kTop = 0.25F;  // texture beyond this lands in the last bin
  std::array<std::uint64_t, kBins> histogram{};
  std::uint64_t counted = 0;
  for (std::size_t i = 0; i < n; ++i) {
    if (!inside[i] || std::sqrt(double(to_outside[i])) - .5 > radius) continue;
    ++histogram[std::size_t(std::clamp(int(texture[i] / kTop * (kBins - 1)), 0, kBins - 1))];
    ++counted;
  }
  float median = 0;
  for (std::uint64_t seen = 0, bin = 0; bin < kBins && counted; ++bin) {
    seen += histogram[bin];
    if (seen * 2 >= counted) {
      median = float(bin) / (kBins - 1) * kTop;
      break;
    }
  }
  // Mean texture of the selected pixels around each pixel.
  std::vector<float> weight(n);
  for (std::size_t i = 0; i < n; ++i) {
    weight[i] = inside[i] ? 1.F : 0.F;
    texture[i] *= weight[i];
  }
  const int reach = std::max(1, int(std::lround(radius)));
  detail::box_blur(texture, rect.width, rect.height, reach, 2, stop);
  detail::box_blur(weight, rect.width, rect.height, reach, 2, stop);
  for (std::size_t i = 0; i < n; ++i) texture[i] = weight[i] > 1e-4F ? texture[i] / weight[i] : 0.F;
  return {std::move(texture), std::max(float(kSmartTexture), float(kSmartSoftness) * median)};
}

}  // namespace

PixelRect refine_edge_domain(const PixelMask& selection, const PixelMask& brush, const RefineEdgeSettings& settings,
                             PixelRect layer_domain) {
  if (selection.empty() && brush.empty()) return {};
  const int reach = int(std::ceil(std::clamp(settings.radius, 0.0, kRefineEdgeMaximumRadius))) + 2;
  PixelRect wanted = selection.empty() ? brush.bounds() : brush.empty() ? selection.bounds()
                                                                       : unite_pixel_rects(selection.bounds(), brush.bounds());
  wanted = widened(wanted, reach);
  return layer_domain.empty() ? wanted : intersected(wanted, layer_domain);
}

std::vector<std::uint8_t> refine_edge_trimap(PixelRect rect, const PixelMask& selection, std::span<const std::uint8_t> rgba,
                                             const PixelMask& add, const PixelMask& erase,
                                             const RefineEdgeSettings& settings, std::stop_token stop) {
  check_pixel_selection_work(rect, stop);
  const auto n = area(rect);
  if (!rgba.empty() && rgba.size() != n * 4) throw std::invalid_argument("Refine Edge colors do not match the region");
  const int w = rect.width, h = rect.height;
  std::vector<std::uint8_t> inside(n), outside(n);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const auto i = std::size_t(y) * std::size_t(w) + std::size_t(x);
      inside[i] = selection.at(rect.x + x, rect.y + y) >= 128;
      outside[i] = !inside[i];
    }
  }
  const double radius = std::clamp(settings.radius, 0.0, kRefineEdgeMaximumRadius);
  std::vector<float> to_inside, to_outside;
  EdgeSoftness soft;
  if (radius > 0) {
    to_inside = detail::squared_feature_distance(inside, w, h, stop);
    to_outside = detail::squared_feature_distance(outside, w, h, stop);
    if (settings.smart_radius && !rgba.empty()) soft = edge_softness(rect, inside, to_outside, radius, rgba, stop);
  }
  std::vector<std::uint8_t> trimap(n);
  parallel_work(std::size_t(h), n, [&](std::size_t row) {
    for (int x = 0; x < w; ++x) {
      const auto i = row * std::size_t(w) + std::size_t(x);
      const int px = rect.x + x, py = rect.y + int(row);
      auto value = inside[i] ? kTrimapForeground : kTrimapBackground;
      if (radius > 0) {
        // Distance from the pixel center to the 50% outline.
        const double distance = std::sqrt(double(inside[i] ? to_outside[i] : to_inside[i])) - .5;
        bool unknown = distance <= radius;
        if (unknown && !soft.softness.empty())
          unknown = distance <= smart_core(radius) || soft.softness[i] >= soft.threshold;
        if (unknown) value = kTrimapUnknown;
      }
      if (add.at(px, py) >= 128) value = kTrimapUnknown;
      if (erase.at(px, py) >= 128) value = inside[i] ? kTrimapForeground : kTrimapBackground;
      // Empty layer pixels hold nothing to select, as in the Refine Matte FX.
      if (value == kTrimapUnknown && !rgba.empty() && rgba[i * 4 + 3] == 0) value = kTrimapBackground;
      trimap[i] = value;
    }
  });
  check_pixel_selection_work(rect, stop);
  return trimap;
}

PixelMask brush_stroke_pixel_mask(std::span<const Point> stroke, double radius, std::stop_token stop) {
  if (stroke.empty() || !std::isfinite(radius) || radius <= 0) return {};
  double x0 = stroke[0].x, y0 = stroke[0].y, x1 = x0, y1 = y0;
  for (const auto& p : stroke) {
    if (!std::isfinite(p.x) || !std::isfinite(p.y)) throw std::invalid_argument("Brush points must be finite");
    x0 = std::min(x0, p.x); y0 = std::min(y0, p.y);
    x1 = std::max(x1, p.x); y1 = std::max(y1, p.y);
  }
  const auto rect = pixel_rect({x0 - radius - 1, y0 - radius - 1, x1 - x0 + 2 * radius + 2, y1 - y0 + 2 * radius + 2});
  check_pixel_selection_work(rect, stop);
  std::vector<std::uint8_t> coverage(area(rect));
  // Each segment touches only its own box, so long strokes stay cheap.
  for (std::size_t s = 0; s < stroke.size(); ++s) {
    const auto a = stroke[s], b = stroke[s + 1 < stroke.size() ? s + 1 : s];
    const double dx = b.x - a.x, dy = b.y - a.y, length = dx * dx + dy * dy;
    const int bx0 = std::max(rect.x, int(std::floor(std::min(a.x, b.x) - radius - 1)));
    const int by0 = std::max(rect.y, int(std::floor(std::min(a.y, b.y) - radius - 1)));
    const int bx1 = std::min(rect.x + rect.width, int(std::ceil(std::max(a.x, b.x) + radius + 1)));
    const int by1 = std::min(rect.y + rect.height, int(std::ceil(std::max(a.y, b.y) + radius + 1)));
    for (int y = by0; y < by1; ++y) {
      for (int x = bx0; x < bx1; ++x) {
        const double px = x + .5 - a.x, py = y + .5 - a.y;
        const double t = length > 0 ? std::clamp((px * dx + py * dy) / length, 0.0, 1.0) : 0.0;
        const double distance = std::hypot(px - t * dx, py - t * dy);
        const auto value = static_cast<std::uint8_t>(std::lround(std::clamp(radius + .5 - distance, 0.0, 1.0) * 255));
        auto& out = coverage[std::size_t(y - rect.y) * std::size_t(rect.width) + std::size_t(x - rect.x)];
        out = std::max(out, value);
      }
    }
  }
  return {rect, std::move(coverage), stop};
}

PixelMask finish_refine_edge(PixelRect rect, const PixelMask& selection, std::span<const std::uint8_t> trimap,
                             std::span<const std::uint8_t> alpha, const RefineEdgeSettings& settings, std::stop_token stop) {
  const auto n = area(rect);
  if (trimap.size() != n || alpha.size() != n) throw std::invalid_argument("Refine Edge matte does not match the region");
  const int smooth = int(std::lround(std::clamp(settings.smooth, 0.0, kRefineEdgeMaximumSmooth)));
  const int feather = int(std::lround(std::clamp(settings.feather, 0.0, kRefineEdgeMaximumFeather)));
  const int margin = smooth + 3 * feather;
  const auto out = widened(rect, margin);
  check_pixel_selection_work(out, stop);
  const int w = out.width, h = out.height;
  std::vector<float> values(area(out));
  parallel_work(std::size_t(h), area(out), [&](std::size_t row) {
    for (int x = 0; x < w; ++x) {
      const int px = out.x + x, py = out.y + int(row);
      float value = selection.at(px, py) / 255.F;
      if (rect.contains(px, py)) {
        const auto i = std::size_t(py - rect.y) * std::size_t(rect.width) + std::size_t(px - rect.x);
        if (trimap[i] == kTrimapUnknown) value = alpha[i] / 255.F;
      }
      values[row * std::size_t(w) + std::size_t(x)] = value;
    }
  });
  if (smooth > 0) {
    // Smooth as Selection > Smooth: a tent, then back to an antialiased outline.
    const int half = std::max(1, smooth / 2);
    detail::box_blur(values, w, h, half, 2, stop);
    const float slope = 2.F * half + 1.F;
    for (auto& value : values) value = std::clamp((value - .5F) * slope + .5F, 0.F, 1.F);
  }
  detail::box_blur(values, w, h, feather, 3, stop);
  const float contrast = float(std::clamp(settings.contrast, 0.0, 0.995));
  const float shift = float(std::clamp(settings.shift_edge, -0.995, 0.995));
  std::vector<std::uint8_t> bytes(area(out));
  parallel_work(std::size_t(h), area(out), [&](std::size_t row) {
    for (int x = 0; x < w; ++x) {
      const auto i = row * std::size_t(w) + std::size_t(x);
      float value = std::clamp((values[i] - .5F) / (1.F - contrast) + .5F, 0.F, 1.F);
      // Shift Edge moves soft edges: outward lifts partial coverage, inward lowers it.
      value = shift >= 0 ? std::min(1.F, value / (1.F - shift)) : std::max(0.F, (value + shift) / (1.F + shift));
      bytes[i] = static_cast<std::uint8_t>(std::lround(value * 255.F));
    }
  });
  check_pixel_selection_work(out, stop);
  return {out, std::move(bytes), stop};
}

}  // namespace vecto::core
