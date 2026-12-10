#include "vecto/core/tracking_masks.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/content_fingerprint.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/primitive_paths.hpp"
#include "vecto/core/rect_geometry.hpp"
#include "vecto/core/tracking_lens.hpp"
#include "vecto/core/primitive_frame.hpp"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <unordered_set>
#include <variant>

namespace vecto::core {
std::string_view tracking_mask_mode_name(TrackingMaskMode mode) noexcept {
  return mode == TrackingMaskMode::include ? "include" : "exclude";
}
std::optional<TrackingMaskMode> tracking_mask_mode_of_name(std::string_view name) noexcept {
  if (name == "exclude") return TrackingMaskMode::exclude;
  if (name == "include") return TrackingMaskMode::include;
  return std::nullopt;
}
namespace {
struct AutoMasksName final {
  TrackingAutoMasks mode;
  std::string_view name, label;
};
constexpr AutoMasksName kAutoMasks[] = {
    {TrackingAutoMasks::off, "off", "Off"},
    {TrackingAutoMasks::subjects, "subjects", "Moving Subjects"},
    {TrackingAutoMasks::sky, "sky", "Sky"},
    {TrackingAutoMasks::subjects_and_sky, "subjects_and_sky", "Subjects and Sky"},
};
} // namespace
std::string_view tracking_auto_masks_name(TrackingAutoMasks mode) noexcept {
  for (const auto& entry : kAutoMasks) {
    if (entry.mode == mode) return entry.name;
  }
  return {};
}
std::string_view tracking_auto_masks_label(TrackingAutoMasks mode) noexcept {
  for (const auto& entry : kAutoMasks) {
    if (entry.mode == mode) return entry.label;
  }
  return {};
}
std::optional<TrackingAutoMasks> tracking_auto_masks_of_name(std::string_view name) noexcept {
  for (const auto& entry : kAutoMasks) {
    if (entry.name == name) return entry.mode;
  }
  return std::nullopt;
}
bool tracking_mask_shape_kind(const Document& doc, const Uuid& id) noexcept {
  return doc.find_primitive(id) || doc.find_path(id) || doc.find_group(id);
}
namespace {
// The shape's own (unsampled) outline geometry, when it has one.
std::optional<CanonicalPath> base_geometry(const Document& doc, const Uuid& id) {
  if (const auto* p = doc.find_primitive(id)) return make_primitive_path(artboard_sized_primitive(doc, *p));
  if (const auto* p = doc.find_path(id)) return evaluate_live_path_corners(*p);
  return std::nullopt;
}
} // namespace
bool hash_tracking_mask_geometry(ContentHasher& hash, const Document& doc, const Uuid& node) {
  const auto geometry = base_geometry(doc, node);
  if (!geometry) return false;
  // The outline alone (verbs, points, fill rule): the path's provenance records carry anchor ids.
  hash << geometry->fill_rule << geometry->elements.size();
  for (const auto& element : geometry->elements) {
    hash << element.verb;
    for (const auto& p : element.points) hash << p.x << p.y;
  }
  return true;
}
bool tracking_mask_contours(const Document& doc, const Uuid& node, const AffineTransform& world,
    std::vector<std::vector<Point>>& contours, bool& even_odd, double tolerance) {
  const auto geometry = base_geometry(doc, node);
  if (!geometry) return false;
  even_odd = geometry->fill_rule == FillRule::even_odd;
  tolerance = std::max(tolerance, 1e-3);
  Point current{}, start{}; // mapped
  std::vector<Point>* contour{};
  const auto begin = [&](Point p) { contours.emplace_back(); contour = &contours.back(); start = current = p; contour->push_back(p); };
  // Uniform steps whose chords stay within `tolerance` of the (mapped) curve: a chord over a
  // parameter interval h deviates at most h^2 / 8 max|B''|.
  const auto steps = [&](double second_difference, double factor) {
    return int(std::clamp(std::ceil(std::sqrt(factor * second_difference / tolerance)), 1., 1024.));
  };
  const auto length = [](Point a, Point b, Point c) { return std::hypot(a.x - 2 * b.x + c.x, a.y - 2 * b.y + c.y); };
  for (const auto& element : geometry->elements) {
    switch (element.verb) {
      case PathVerb::move: begin(transform_point(world, element.points[0])); break;
      case PathVerb::line: if (!contour) begin(current); current = transform_point(world, element.points[0]); contour->push_back(current); break;
      case PathVerb::quadratic: {
        if (!contour) begin(current);
        const Point p1 = transform_point(world, element.points[0]), p2 = transform_point(world, element.points[1]);
        const int n = steps(length(current, p1, p2), .25);
        for (int i = 1; i <= n; ++i) {
          const double t = double(i) / n, u = 1 - t;
          contour->push_back({u * u * current.x + 2 * u * t * p1.x + t * t * p2.x, u * u * current.y + 2 * u * t * p1.y + t * t * p2.y});
        }
        current = p2; break;
      }
      case PathVerb::cubic: {
        if (!contour) begin(current);
        const Point p1 = transform_point(world, element.points[0]), p2 = transform_point(world, element.points[1]),
            p3 = transform_point(world, element.points[2]);
        const int n = steps(std::max(length(current, p1, p2), length(p1, p2, p3)), .75);
        for (int i = 1; i <= n; ++i) {
          const double t = double(i) / n, u = 1 - t, a = u * u * u, b = 3 * u * u * t, c = 3 * u * t * t, d = t * t * t;
          contour->push_back({a * current.x + b * p1.x + c * p2.x + d * p3.x, a * current.y + b * p1.y + c * p2.y + d * p3.y});
        }
        current = p3; break;
      }
      case PathVerb::close: current = start; contour = nullptr; break;
    }
  }
  std::erase_if(contours, [](const std::vector<Point>& c) { return c.size() < 3; });
  return true;
}
void PixelCoverage::build_zero(const std::uint8_t* map, int w, int h, std::size_t stride) {
  width = std::max(w, 0); height = std::max(h, 0);
  columns = (width + kTile - 1) / kTile; rows = (height + kTile - 1) / kTile;
  bits.assign(std::size_t(columns) * std::size_t(rows), 0);
  sums.assign(std::size_t(columns + 1) * std::size_t(rows + 1), 0);
  if (!map || !width || !height) return;
  for (int y = 0; y < height; ++y) {
    const auto* row = map + std::size_t(y) * stride;
    auto* words = bits.data() + std::size_t(y / kTile) * std::size_t(columns);
    const int shift = (y % kTile) * kTile;
    int x = 0;
    // Eight pixels at a time: a byte is flagged when it is 0 (exact per byte).
    for (; std::endian::native == std::endian::little && x + 8 <= width; x += 8) {
      std::uint64_t v; std::memcpy(&v, row + x, 8);
      if (v == ~std::uint64_t{}) continue;
      constexpr std::uint64_t low7 = 0x7F7F7F7F7F7F7F7FULL, high = 0x8080808080808080ULL;
      const std::uint64_t zero = ~(((v & low7) + low7) | v) & high; // 0x80 in each zero byte
      if (!zero) continue;
      const auto packed = std::uint64_t(((zero >> 7) * 0x0102040810204080ULL) >> 56); // byte k -> bit k
      words[x / kTile] |= packed << shift;
    }
    for (; x < width; ++x) if (!row[x]) words[x / kTile] |= std::uint64_t{1} << (shift + x % kTile);
  }
  for (int r = 0; r < rows; ++r)
    for (int c = 0; c < columns; ++c) {
      const auto at = [&](int rr, int cc) -> std::uint32_t& { return sums[std::size_t(rr) * std::size_t(columns + 1) + std::size_t(cc)]; };
      at(r + 1, c + 1) = (bits[std::size_t(r) * std::size_t(columns) + std::size_t(c)] != 0) + at(r, c + 1) + at(r + 1, c) - at(r, c);
    }
}
bool PixelCoverage::test(int x, int y) const noexcept {
  if (x < 0 || y < 0 || x >= width || y >= height || bits.empty()) return false;
  return (bits[std::size_t(y / kTile) * std::size_t(columns) + std::size_t(x / kTile)] >> ((y % kTile) * kTile + x % kTile)) & 1;
}
bool PixelCoverage::any(int x0, int y0, int x1, int y1) const noexcept {
  x0 = std::max(x0, 0); y0 = std::max(y0, 0); x1 = std::min(x1, width); y1 = std::min(y1, height);
  if (x1 <= x0 || y1 <= y0 || empty()) return false;
  const auto count = [&](int c0, int r0, int c1, int r1) {
    const auto at = [&](int r, int c) { return sums[std::size_t(r) * std::size_t(columns + 1) + std::size_t(c)]; };
    return at(r1, c1) - at(r0, c1) - at(r1, c0) + at(r0, c0);
  };
  // Every tile the rectangle touches: none flagged -> false.
  const int c0 = x0 / kTile, r0 = y0 / kTile, c1 = (x1 - 1) / kTile + 1, r1 = (y1 - 1) / kTile + 1;
  if (!count(c0, r0, c1, r1)) return false;
  // Tiles wholly inside: any flagged -> true.
  const int ic0 = (x0 + kTile - 1) / kTile, ir0 = (y0 + kTile - 1) / kTile, ic1 = x1 / kTile, ir1 = y1 / kTile;
  if (ic1 > ic0 && ir1 > ir0 && count(ic0, ir0, ic1, ir1)) return true;
  // The partially covered border tiles: their flagged bits inside the rectangle.
  for (int r = r0; r < r1; ++r)
    for (int c = c0; c < c1; ++c) {
      if (r >= ir0 && r < ir1 && c >= ic0 && c < ic1) continue;
      const auto word = bits[std::size_t(r) * std::size_t(columns) + std::size_t(c)];
      if (!word) continue;
      const int lx = std::max(x0 - c * kTile, 0), hx = std::min(x1 - c * kTile, kTile);
      const int ly = std::max(y0 - r * kTile, 0), hy = std::min(y1 - r * kTile, kTile);
      const std::uint64_t columns_mask = ((std::uint64_t{1} << hx) - 1) & ~((std::uint64_t{1} << lx) - 1);
      std::uint64_t window{};
      for (int y = ly; y < hy; ++y) window |= columns_mask << (y * kTile);
      if (word & window) return true;
    }
  return false;
}
AnalysisMask rasterize_tracking_masks(std::span<const TrackingMaskOutline> outlines, std::uint32_t width, std::uint32_t height) {
  AnalysisMask result; result.width = width; result.height = height;
  if (outlines.empty() || !width || !height) return result;
  const bool start_usable = outlines.front().mode == TrackingMaskMode::exclude;
  result.usable.assign(std::size_t(width) * height, start_usable ? 255 : 0);
  int left = int(width), top = int(height), right = 0, bottom = 0;
  if (!start_usable) { left = 0; top = 0; right = int(width); bottom = int(height); }
  struct Edge { double x0, y0, x1, y1; int winding; };
  std::vector<Edge> edges;
  std::vector<std::pair<double, int>> crossings;
  for (const auto& outline : outlines) {
    edges.clear();
    double y_low = 1e300, y_high = -1e300;
    for (const auto& contour : outline.contours) {
      if (contour.size() < 3) continue;
      for (std::size_t i = 0; i < contour.size(); ++i) {
        const auto a = contour[i], b = contour[(i + 1) % contour.size()];
        if (!std::isfinite(a.x) || !std::isfinite(a.y) || !std::isfinite(b.x) || !std::isfinite(b.y) || a.y == b.y) continue;
        if (a.y < b.y) edges.push_back({a.x, a.y, b.x, b.y, 1}); else edges.push_back({b.x, b.y, a.x, a.y, -1});
        y_low = std::min({y_low, a.y, b.y}); y_high = std::max({y_high, a.y, b.y});
      }
    }
    if (edges.empty()) continue;
    std::ranges::sort(edges, {}, &Edge::y0);
    // Rows whose pixel centre (y + .5) lies in [y_low, y_high).
    const int first = int(std::clamp(std::ceil(y_low - .5), 0., double(height)));
    const int last = int(std::clamp(std::ceil(y_high - .5), 0., double(height))) - 1;
    const std::uint8_t value = outline.mode == TrackingMaskMode::include ? 255 : 0;
    std::size_t next = 0;
    std::vector<std::size_t> active;
    for (int y = first; y <= last; ++y) {
      const double centre = y + .5;
      while (next < edges.size() && edges[next].y0 <= centre) active.push_back(next++);
      std::erase_if(active, [&](std::size_t e) { return edges[e].y1 <= centre; });
      crossings.clear();
      for (const auto e : active) {
        const auto& edge = edges[e];
        if (edge.y0 > centre) continue;
        crossings.emplace_back(edge.x0 + (centre - edge.y0) * (edge.x1 - edge.x0) / (edge.y1 - edge.y0), edge.winding);
      }
      if (crossings.size() < 2) continue;
      std::ranges::sort(crossings);
      int winding = 0;
      auto* row = result.usable.data() + std::size_t(y) * width;
      for (std::size_t i = 0; i + 1 < crossings.size(); ++i) {
        winding += outline.even_odd ? 1 : crossings[i].second;
        const bool inside = outline.even_odd ? (winding & 1) != 0 : winding != 0;
        if (!inside) continue;
        // Pixels whose centre x + .5 lies in [crossing i, crossing i + 1).
        const int x0 = int(std::clamp(std::ceil(crossings[i].first - .5), 0., double(width)));
        const int x1 = int(std::clamp(std::ceil(crossings[i + 1].first - .5), 0., double(width)));
        if (x1 <= x0) continue;
        std::memset(row + x0, value, std::size_t(x1 - x0));
        if (!value) { left = std::min(left, x0); right = std::max(right, x1); top = std::min(top, y); bottom = std::max(bottom, y + 1); }
      }
    }
  }
  if (right > left && bottom > top) {
    result.left = left; result.top = top; result.right = right; result.bottom = bottom;
    result.coverage.build_zero(result.usable.data(), int(width), int(height), width);
  } else result.usable.clear();
  return result;
}
} // namespace vecto::core
