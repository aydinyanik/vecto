#include "vecto/core/paint_tip.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/geometry/brush.hpp"
#include "paint_stroke_parallel.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <list>
#include <mutex>
#include <numbers>
#include <unordered_map>

namespace vecto::core {
namespace {

struct TipShape {
  std::vector<std::vector<Point>> contours;  // dab space
  bool even_odd{};
};

// Signed distance to a union of shapes: each shape keeps its own fill rule, and
// the union is the minimum of their signed distances, so edges of one shape
// inside another never leave a rim.
std::shared_ptr<const PaintTipShape> build_tip(const std::vector<TipShape>& shapes) {
  double reach = 0;
  std::size_t edges = 0;
  std::array<double, 4> bounds{1e30, 1e30, -1e30, -1e30};
  for (const auto& shape : shapes)
    for (const auto& contour : shape.contours) {
      edges += contour.size();
      for (const auto& point : contour) {
        if (!std::isfinite(point.x) || !std::isfinite(point.y)) return nullptr;
        reach = std::max(reach, std::hypot(point.x, point.y));
        bounds = {std::min(bounds[0], point.x), std::min(bounds[1], point.y),
                  std::max(bounds[2], point.x), std::max(bounds[3], point.y)};
      }
    }
  if (edges == 0 || !(reach > 1e-6) || reach > 64) return nullptr;
  auto tip = std::make_shared<PaintTipShape>();
  constexpr int n = PaintTipShape::kSize;
  // A margin of a few texels keeps the antialiased rim inside the domain.
  tip->extent = reach * (1 + 4.0 / n);
  tip->distance.resize(std::size_t(n) * n);
  tip->bounds = bounds;
  const double texel = 2 * tip->extent / n;
  std::array<double, n> depths{};
  paint_stroke_parallel(n, std::size_t(n) * n * edges, [&](std::size_t row) {
    const int j = int(row);
    for (int i = 0; i < n; ++i) {
      const Point p{-tip->extent + (i + .5) * texel, -tip->extent + (j + .5) * texel};
      double signed_distance = 1e30;
      for (const auto& shape : shapes) {
        double nearest = 1e30;
        int winding = 0, crossings = 0;
        for (const auto& contour : shape.contours) {
          for (std::size_t k = 0; k < contour.size(); ++k) {
            const auto a = contour[k], b = contour[(k + 1) % contour.size()];
            const double ex = b.x - a.x, ey = b.y - a.y, length = ex * ex + ey * ey;
            const double t = length > 0 ? std::clamp(((p.x - a.x) * ex + (p.y - a.y) * ey) / length, 0.0, 1.0) : 0.0;
            nearest = std::min(nearest, std::hypot(p.x - a.x - ex * t, p.y - a.y - ey * t));
            if ((a.y <= p.y) != (b.y <= p.y)) {
              const double x = a.x + (p.y - a.y) / ey * ex;
              if (x > p.x) { ++crossings; winding += b.y > a.y ? 1 : -1; }
            }
          }
        }
        const bool inside = shape.even_odd ? (crossings & 1) != 0 : winding != 0;
        signed_distance = std::min(signed_distance, inside ? -nearest : nearest);
      }
      tip->distance[std::size_t(j) * n + std::size_t(i)] = static_cast<float>(signed_distance);
      depths[row] = std::max(depths[row], -signed_distance);
    }
  });
  tip->depth = std::max(*std::ranges::max_element(depths), texel);
  return tip;
}

// Clips a closed contour to low <= x <= high (Sutherland-Hodgman). Concave
// contours may gain edges along the cut, which fill rules ignore.
std::vector<Point> clip_x(const std::vector<Point>& contour, double low, double high) {
  std::vector<Point> current = contour, next;
  for (int side = 0; side < 2; ++side) {
    const auto inside = [&](Point p) { return side == 0 ? p.x >= low : p.x <= high; };
    const double edge = side == 0 ? low : high;
    next.clear();
    for (std::size_t k = 0; k < current.size(); ++k) {
      const auto a = current[k], b = current[(k + 1) % current.size()];
      if (inside(a)) next.push_back(a);
      if (inside(a) != inside(b)) {
        const double t = (edge - a.x) / (b.x - a.x);
        next.push_back({edge, a.y + (b.y - a.y) * t});
      }
    }
    std::swap(current, next);
    if (current.size() < 3) return {};
  }
  return current;
}

// Bounded tip memory: artwork tips are cached by content up to 32 MB.
constexpr std::size_t kTipCacheBytes = std::size_t(32) << 20;
struct TipCache {
  std::mutex mutex;
  std::list<std::pair<std::uint64_t, std::shared_ptr<const PaintTipShape>>> order;
  std::unordered_map<std::uint64_t, decltype(order)::iterator> entries;
  std::size_t bytes{};
};

}  // namespace

std::shared_ptr<const PaintTipShape> make_paint_tip(const std::vector<std::vector<Point>>& source, bool even_odd) {
  TipShape shape{{}, even_odd};
  for (const auto& contour : source) {
    if (contour.size() < 3) continue;
    auto& scaled = shape.contours.emplace_back();
    for (const auto& point : contour) scaled.push_back({point.x * 2, point.y * 2});
  }
  return build_tip({shape});
}

std::shared_ptr<const PaintTipShape> paint_art_tip(const std::vector<const BrushArtShape*>& shapes,
                                                   double low, double high, double center) {
  std::uint64_t key = 1469598103934665603ULL;
  const auto mix = [&](double value) {
    std::uint64_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    key = (key ^ bits) * 1099511628211ULL;
  };
  mix(low); mix(high); mix(center);
  for (const auto* shape : shapes) {
    mix(shape->even_odd ? 1 : 2);
    for (const auto& contour : shape->contours) {
      mix(double(contour.size()));
      for (const auto& point : contour) { mix(point.x); mix(point.y); }
    }
  }
  static TipCache cache;
  {
    std::lock_guard lock(cache.mutex);
    if (const auto found = cache.entries.find(key); found != cache.entries.end()) {
      cache.order.splice(cache.order.begin(), cache.order, found->second);
      return found->second->second;
    }
  }
  std::vector<TipShape> clipped;
  const bool clip = std::isfinite(low) || std::isfinite(high);
  for (const auto* shape : shapes) {
    TipShape result{{}, shape->even_odd};
    for (const auto& contour : shape->contours) {
      auto part = clip ? clip_x(contour, low, high) : contour;
      if (part.size() < 3) continue;
      for (auto& point : part) point = {(point.x - center) * 2, point.y * 2};
      result.contours.push_back(std::move(part));
    }
    if (!result.contours.empty()) clipped.push_back(std::move(result));
  }
  auto tip = clipped.empty() ? nullptr : build_tip(clipped);
  if (!tip) return nullptr;
  std::lock_guard lock(cache.mutex);
  if (cache.entries.contains(key)) return tip;
  const std::size_t size = tip->distance.size() * sizeof(float);
  while (!cache.order.empty() && cache.bytes + size > kTipCacheBytes) {
    cache.bytes -= cache.order.back().second->distance.size() * sizeof(float);
    cache.entries.erase(cache.order.back().first);
    cache.order.pop_back();
  }
  cache.order.emplace_front(key, tip);
  cache.entries[key] = cache.order.begin();
  cache.bytes += size;
  return tip;
}

std::shared_ptr<const PaintTipShape> paint_image_tip(const BrushTextureImage& image) {
  if (image.pixels.empty() || image.width == 0 || image.height == 0) return nullptr;
  constexpr std::size_t kImageTipBytes = 48U << 20U;
  struct Entry { std::uint64_t key; std::size_t bytes; std::shared_ptr<const PaintTipShape> tip; };
  static std::mutex mutex;
  static std::list<Entry> cache;  // most recently used first
  static std::size_t total{};
  const std::uint64_t key = image.pixels.hash() ^ (std::uint64_t(image.width) << 32U) ^ image.height;
  {
    std::lock_guard lock(mutex);
    for (auto it = cache.begin(); it != cache.end(); ++it)
      if (it->key == key) { cache.splice(cache.begin(), cache, it); return cache.front().tip; }
  }
  auto tip = std::make_shared<PaintTipShape>();
  // The vector quad (longest side 1 tip unit) doubled into dab space.
  const auto quad = geometry::brush_image_tip_contour(image);
  tip->bounds = {quad[0].x * 2, quad[0].y * 2, quad[2].x * 2, quad[2].y * 2};
  tip->image.push_back({int(image.width), int(image.height), image.pixels.bytes()});
  std::size_t bytes = image.pixels.size();
  while (tip->image.back().width > 1 || tip->image.back().height > 1) {
    const auto& from = tip->image.back();
    PaintTipShape::ImageLevel next{std::max(1, from.width / 2), std::max(1, from.height / 2), {}};
    next.texels.resize(std::size_t(next.width) * std::size_t(next.height));
    for (int y = 0; y < next.height; ++y) {
      const std::int64_t top = std::int64_t(y) * from.height;
      const std::int64_t bottom = std::int64_t(y + 1) * from.height;
      const int y0 = int(top / next.height);
      const int y1 = int((bottom - 1) / next.height);
      for (int x = 0; x < next.width; ++x) {
        const std::int64_t left = std::int64_t(x) * from.width;
        const std::int64_t right = std::int64_t(x + 1) * from.width;
        const int x0 = int(left / next.width);
        const int x1 = int((right - 1) / next.width);
        double sum = 0;
        for (int j = y0; j <= y1; ++j) {
          const auto wy = std::min(bottom, std::int64_t(j + 1) * next.height)
              - std::max(top, std::int64_t(j) * next.height);
          for (int i = x0; i <= x1; ++i) {
            const auto wx = std::min(right, std::int64_t(i + 1) * next.width)
                - std::max(left, std::int64_t(i) * next.width);
            sum += double(from.texels[std::size_t(j) * std::size_t(from.width) + std::size_t(i)])
                * double(wx) * double(wy);
          }
        }
        const double area = double(from.width) * double(from.height);
        next.texels[std::size_t(y) * std::size_t(next.width) + std::size_t(x)] =
            static_cast<std::uint8_t>(std::clamp(std::lround(sum / area), 0L, 255L));
      }
    }
    bytes += next.texels.size();
    tip->image.push_back(std::move(next));
  }
  std::lock_guard lock(mutex);
  for (const auto& entry : cache) if (entry.key == key) return entry.tip;
  while (!cache.empty() && total + bytes > kImageTipBytes) { total -= cache.back().bytes; cache.pop_back(); }
  cache.push_front({key, bytes, tip});
  total += bytes;
  return tip;
}

std::shared_ptr<const PaintTipShape> builtin_paint_tip(BrushTip kind) {
  if (kind == BrushTip::round) return nullptr;
  static std::array<std::shared_ptr<const PaintTipShape>, 4> tips;
  static std::array<std::once_flag, 4> once;
  const auto index = static_cast<std::size_t>(kind);
  if (index >= tips.size()) return nullptr;
  std::call_once(once[index], [&] { tips[index] = make_paint_tip({geometry::brush_tip_contour(kind, 48)}); });
  return tips[index];
}

std::vector<Point> paint_tip_outline(const AppearanceEntry& p, Point center, double radius) {
  if (p.brush_family == BrushFamily::none || (p.brush_tip == BrushTip::round && !(p.brush_flattening > 0)) ||
      ((p.brush_family == BrushFamily::art || p.brush_family == BrushFamily::pattern ||
        p.brush_family == BrushFamily::scatter) && !p.brush_art.empty()))
    return {};
  // As the dabber places a dab: direction and flips, then size and flattening,
  // then the nib angle. Tip contours have radius 0.5, so they double.
  std::array<double, 4> source{1, 0, 0, 1};
  switch (p.brush_direction) {
    case BrushDirection::left: source = {-1, 0, 0, -1}; break;
    case BrushDirection::up: source = {0, -1, 1, 0}; break;
    case BrushDirection::down: source = {0, 1, -1, 0}; break;
    default: break;
  }
  if (p.brush_flip_along) { source[0] = -source[0]; source[1] = -source[1]; }
  if (p.brush_flip_across) { source[2] = -source[2]; source[3] = -source[3]; }
  const double angle = std::clamp(p.brush_angle, -360000.0, 360000.0) * std::numbers::pi / 180;
  const double ca = std::cos(angle), sa = std::sin(angle);
  const double along = 2 * radius, across = 2 * radius * (1 - std::clamp(p.brush_flattening, 0.0, .99));
  std::vector<Point> outline;
  const bool image = p.brush_tip == BrushTip::image && !p.brush_behavior.get().tip_image.pixels.empty();
  for (const auto& point : image ? geometry::brush_image_tip_contour(p.brush_behavior.get().tip_image)
                                 : geometry::brush_tip_contour(p.brush_tip, 96)) {
    const double x = (source[0] * point.x + source[1] * point.y) * along;
    const double y = (source[2] * point.x + source[3] * point.y) * across;
    outline.push_back({center.x + ca * x - sa * y, center.y + sa * x + ca * y});
  }
  return outline;
}

}  // namespace vecto::core
