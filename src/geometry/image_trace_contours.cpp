#include "image_trace_fit.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace vecto::geometry::image_trace_detail {
namespace {
using core::Point;
struct Edge final { std::uint32_t pixel{}; unsigned side{}; };
struct Vertex final { int x{}, y{}; };
struct Reference final { std::uint32_t chain{}; bool reverse{}; };
using Loop = std::vector<Reference>;
constexpr std::array<int, 4> dx{1, 0, -1, 0}, dy{0, 1, 0, -1};
constexpr std::array<int, 4> sx{0, 1, 1, 0}, sy{0, 0, 1, 1};
class Boundaries final {
 public:
  Boundaries(const Segmentation& s, const TracePixels& pixels, const core::ImageTraceIntent& intent)
      : s_(s), pixels_(pixels), intent_(intent), visited_(s.labels.size()) {}
  std::uint32_t label(int x, int y) const {
    return x >= 0 && y >= 0 && x < int(s_.width) && y < int(s_.height)
        ? s_.labels[std::size_t(y)*s_.width+std::size_t(x)] : 0;
  }
  Vertex start(Edge e) const {
    return {int(e.pixel%s_.width)+sx[e.side], int(e.pixel/s_.width)+sy[e.side]};
  }
  std::uint32_t across(Edge e) const {
    const auto x = int(e.pixel%s_.width), y = int(e.pixel/s_.width);
    return label(x+dy[e.side], y-dx[e.side]);
  }
  std::uint64_t key(Edge e) const {
    auto v = start(e);
    v.x += std::min(0, dx[e.side]); v.y += std::min(0, dy[e.side]);
    return 2*(std::uint64_t(v.y)*(s_.width+1)+std::uint64_t(v.x)) + (e.side%2);
  }
  bool visited(Edge e) const { return (visited_[e.pixel] & (1u << e.side)) != 0; }
  bool junction(Vertex v) const {
    std::array<std::uint32_t, 4> a{label(v.x-1, v.y-1), label(v.x, v.y-1),
                                 label(v.x, v.y), label(v.x-1, v.y)};
    unsigned transitions{};
    for (unsigned i = 0; i < 4; ++i) transitions += a[i] != a[(i+1)%4];
    return transitions > 2;
  }
  double tolerance(Edge e, double requested) const {
    auto thickness = unsigned(s_.thickness[e.pixel]);
    const auto x = int(e.pixel%s_.width)+dy[e.side], y = int(e.pixel/s_.width)-dx[e.side];
    if (x >= 0 && y >= 0 && x < int(s_.width) && y < int(s_.height))
      thickness = std::min(thickness, unsigned(s_.thickness[std::size_t(y)*s_.width+std::size_t(x)]));
    const auto luma = [&](std::uint32_t id) {
      const auto& r = s_.regions[id];
      return r.a > 0 ? (.2126*r.r+.7152*r.g+.0722*r.b)/r.a : 1.0;
    };
    const auto contrast = std::abs(luma(s_.labels[e.pixel])-luma(across(e)));
    return std::min(requested/(1+.5*contrast), .15*thickness);
  }
  Chain::Crossing crossing(Edge e) const {
    const auto x = int(e.pixel%s_.width), y = int(e.pixel/s_.width);
    const auto ox = x+dy[e.side], oy = y-dx[e.side];
    const auto vertex = start(e);
    Chain::Crossing result{{vertex.x+.5*dx[e.side], vertex.y+.5*dy[e.side]},
                          tolerance(e, intent_.tolerance), .35};
    if (ox < 0 || oy < 0 || ox >= int(s_.width) || oy >= int(s_.height)) return result;
    const auto other = std::size_t(oy)*s_.width+std::size_t(ox);
    const auto& a = pixels_.rgba[e.pixel];
    const auto& b = pixels_.rgba[other];
    double t = .5;
    const auto luma = [](const auto& c) { return c[3] > 0 ? (.2126*c[0]+.7152*c[1]+.0722*c[2])/c[3] : 1.; };
    const auto threshold = intent_.threshold <= .04045 ? intent_.threshold/12.92
        : std::pow((intent_.threshold+.055)/1.055, 2.4);
    const auto la = luma(a), lb = luma(b);
    if (intent_.mode == core::ImageTraceMode::monochrome && a[3] > 0 && b[3] > 0 &&
        (la < threshold) != (lb < threshold)) {
      t = (threshold-la)/(lb-la);
      if ((la > .001 && la < .999) || (lb > .001 && lb < .999)) result.uncertainty = 0;
    } else {
      const auto mean = [&](std::size_t pixel) {
        const auto id = s_.labels[pixel];
        const auto& r = s_.regions[id];
        if (r.count) return std::array<double, 4>{r.r/r.count, r.g/r.count, r.b/r.count, r.a/r.count};
        const auto& c = pixels_.rgba[s_.color_sources.empty() ? pixel : s_.color_sources[pixel]];
        return std::array<double, 4>{c[0], c[1], c[2], c[3]};
      };
      const auto left = mean(e.pixel), right = mean(other);
      double length{}, pa{}, pb{};
      for (unsigned k = 0; k < 4; ++k) {
        const auto delta = right[k]-left[k];
        length += delta*delta;
        pa += (a[k]-left[k])*delta; pb += (b[k]-left[k])*delta;
      }
      if (length > 1e-10 && pb-pa > length*1e-4) {
        const auto crossing = (.5*length-pa)/(pb-pa);
        if (crossing >= 0 && crossing <= 1) t = crossing;
        // A photograph's deviation from a region's average is not evidence of
        // measured antialias coverage. Treating it as such forces noisy palette
        // boundaries to retain subpixel detail which the source never specified.
        if (!s_.color_sources.empty() && (s_.color_sources[e.pixel] != e.pixel ||
                                         s_.color_sources[other] != other)) result.uncertainty = 0;
      }
    }
    // Crossing positions lie between pixel CENTERS. Pixel corners are not
    // contour samples; following them recreates the raster's staircase.
    t = std::clamp(t, .05, .95);
    result.position = {x+.5+t*dy[e.side], y+.5-t*dx[e.side]};
    return result;
  }
  std::vector<Edge> loop(Edge first) {
    std::vector<Edge> edges;
    auto edge = first;
    const auto id = s_.labels[first.pixel];
    do {
      if (visited(edge) || ++count > maximum_edges) { failed = true; return {}; }
      visited_[edge.pixel] |= std::uint8_t(1u << edge.side);
      edges.push_back(edge);
      auto v = start(edge); v.x += dx[edge.side]; v.y += dy[edge.side];
      bool found{};
      // Right-hand face walk keeps diagonally touching components separate.
      for (const auto turn : {1u, 0u, 3u, 2u}) {
        const auto side = (edge.side+turn)%4;
        const int x = v.x-sx[side], y = v.y-sy[side];
        if (label(x, y) != id) continue;
        Edge next{std::uint32_t(y)*s_.width+std::uint32_t(x), side};
        if (across(next) == id) continue;
        edge = next; found = true; break;
      }
      if (!found) { failed = true; return {}; }
    } while (edge.pixel != first.pixel || edge.side != first.side);
    return edges;
  }
  std::size_t count{};
  bool failed{};
 private:
  const Segmentation& s_;
  const TracePixels& pixels_;
  const core::ImageTraceIntent& intent_;
  std::vector<std::uint8_t> visited_;
};
void append(core::CanonicalPath& path, const Chain& chain, bool reverse, bool first) {
  if (chain.fitted.empty()) return;
  if (first) path.elements.push_back({core::PathVerb::move,
      {reverse ? chain.fitted.back().end : chain.fitted.front().start, {}, {}}});
  for (std::size_t i = 0; i < chain.fitted.size(); ++i) {
    const auto& s = chain.fitted[reverse ? chain.fitted.size()-1-i : i];
    if (s.line) path.elements.push_back({core::PathVerb::line, {reverse ? s.start : s.end, {}, {}}});
    else path.elements.push_back({core::PathVerb::cubic,
        {reverse ? s.control2 : s.control1, reverse ? s.control1 : s.control2, reverse ? s.start : s.end}});
  }
}
} // namespace

ImageTraceResult contours(const Segmentation& segmentation, const TracePixels& pixels, const core::ImageTraceIntent& intent,
                          const ImageTraceParallel& run) {
  ImageTraceResult result;
  result.pixels = segmentation.labels.size();
  Boundaries boundaries(segmentation, pixels, intent);
  std::vector<Chain> chains;
  std::unordered_map<std::uint64_t, std::uint32_t> shared;
  std::vector<std::vector<Loop>> regions(segmentation.regions.size());
  for (std::size_t pixel = 0; pixel < segmentation.labels.size(); ++pixel) {
    const auto region = segmentation.labels[pixel];
    if (!region) continue;
    for (unsigned side = 0; side < 4; ++side) {
      const Edge first{std::uint32_t(pixel), side};
      if (boundaries.visited(first) || boundaries.across(first) == region) continue;
      auto edges = boundaries.loop(first);
      if (boundaries.failed) {
        result.error = boundaries.count > maximum_edges
            ? "Image Trace exceeds four million boundary edges; reduce Colors or use Monochrome"
            : "Image Trace could not construct a closed region boundary";
        return result;
      }
      std::vector<std::size_t> splits;
      for (std::size_t i = 0; i < edges.size(); ++i)
        if (boundaries.junction(boundaries.start(edges[i]))) splits.push_back(i);
      const bool closed = splits.empty();
      if (closed) {
        // A shared closed boundary uses the same start vertex in either winding.
        const auto less = [&](Edge a, Edge b) {
          const auto p = boundaries.start(a), q = boundaries.start(b);
          return p.y == q.y ? p.x < q.x : p.y < q.y;
        };
        splits.push_back(std::size_t(std::min_element(edges.begin(), edges.end(), less)-edges.begin()));
      }
      Loop loop;
      for (std::size_t part = 0; part < splits.size(); ++part) {
        const auto begin = splits[part];
        auto end = splits[(part+1)%splits.size()];
        if (end <= begin) end += edges.size();
        Chain chain;
        chain.points.reserve(end-begin+1);
        chain.crossings.reserve(end-begin);
        chain.closed = closed;
        auto key = std::numeric_limits<std::uint64_t>::max();
        for (auto i = begin; i < end; ++i) {
          const auto edge = edges[i%edges.size()];
          const auto p = boundaries.start(edge);
          chain.points.push_back({double(p.x), double(p.y)});
          chain.crossings.push_back(boundaries.crossing(edge));
          key = std::min(key, boundaries.key(edge));
        }
        const auto finish = boundaries.start(edges[end%edges.size()]);
        chain.points.push_back({double(finish.x), double(finish.y)});
        const auto a = closed ? chain.points[1] : chain.points.front();
        const auto b = closed ? chain.points[chain.points.size()-2] : chain.points.back();
        const bool reverse = a.y == b.y ? a.x > b.x : a.y > b.y;
        if (reverse) {
          std::reverse(chain.points.begin(), chain.points.end());
          std::reverse(chain.crossings.begin(), chain.crossings.end());
        }
        const auto [entry, added] = shared.emplace(key, std::uint32_t(chains.size()));
        if (added) chains.push_back(std::move(chain));
        loop.push_back({entry->second, reverse});
      }
      regions[region].push_back(std::move(loop));
    }
  }
  parallel(run, chains.size(), [&](std::size_t begin, std::size_t end) {
    for (auto i = begin; i < end; ++i) fit_chain(chains[i], intent.corner_angle);
  });
  result.boundary_edges = boundaries.count;
  for (std::size_t id = 1; id < regions.size(); ++id) {
    auto path = std::make_shared<core::CanonicalPath>();
    path->fill_rule = core::FillRule::even_odd;
    for (const auto& loop : regions[id]) {
      for (std::size_t i = 0; i < loop.size(); ++i) append(*path, chains[loop[i].chain], loop[i].reverse, i == 0);
      path->elements.push_back({core::PathVerb::close, {}});
    }
    result.elements += path->elements.size();
    if (result.elements > maximum_elements) {
      result.regions.clear();
      result.error = "Image Trace exceeds one million path elements; reduce Colors or use Monochrome";
      return result;
    }
    const auto& region = segmentation.regions[id];
    // Bounds include the possible fitting excursion; geometry remains in pixels.
    const auto margin = std::max(1., intent.tolerance);
    path->bounds = {double(region.left)-margin, double(region.top)-margin,
        double(region.right-region.left)+2*margin, double(region.bottom-region.top)+2*margin};
    result.bytes += sizeof(core::CanonicalPath)+path->elements.capacity()*sizeof(core::PathElement);
    auto color = region.color;
    color.alpha = region.a/region.count;
    result.regions.push_back({std::move(path), color});
  }
  result.bytes += result.regions.capacity()*sizeof(ImageTraceRegion);
  return result;
}
} // namespace vecto::geometry::image_trace_detail
