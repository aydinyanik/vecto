#include "image_trace_color.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>
#include <span>

namespace vecto::geometry::image_trace_detail {
namespace {
struct Histogram final { double r{}, g{}, b{}; std::uint32_t count{}; };
TracePalette palette(const TracePixels& input, std::span<const std::uint32_t> sources, unsigned count,
                                  const ImageTraceParallel& run) {
  std::vector<Histogram> histogram(bins);
  for (const auto source : sources) {
    const auto c = straight(input.rgba[source]);
    if (c[3] <= 0) continue;
    auto& h = histogram[bin(c)];
    h.r += c[0]; h.g += c[1]; h.b += c[2]; ++h.count;
  }
  std::vector<Lab> colors;
  std::vector<std::uint32_t> occupied;
  std::size_t first{};
  std::uint32_t largest{};
  for (std::uint32_t i = 0; i < bins; ++i) if (histogram[i].count) {
    const auto& h = histogram[i];
    if (h.count > largest) { largest = h.count; first = occupied.size(); }
    occupied.push_back(i);
    colors.push_back(perceptual(h.r/h.count, h.g/h.count, h.b/h.count));
  }
  TracePalette result;
  result.mapping.resize(bins); result.samples.resize(bins);
  if (colors.empty()) return result;
  count = std::min(count, static_cast<unsigned>(colors.size()));
  std::vector<float> nearest(colors.size(), std::numeric_limits<float>::max());
  std::vector<std::uint16_t> assignment(colors.size());
  // Farthest-first minimizes worst color error rather than discarding rare
  // colors by population. A tiny ring competes on contrast, not pixel area.
  for (unsigned index = 0; index < count; ++index) {
    const auto center = colors[first];
    result.centers.push_back(center);
    const auto& h = histogram[occupied[first]];
    result.colors.push_back({h.r/h.count, h.g/h.count, h.b/h.count});
    parallel(run, colors.size(), [&](std::size_t begin, std::size_t end) {
      for (auto i = begin; i < end; ++i) {
        const auto d = distance(colors[i], center);
        if (d < nearest[i]) { nearest[i] = d; assignment[i] = std::uint16_t(index); }
      }
    });
    first = std::size_t(std::max_element(nearest.begin(), nearest.end()) - nearest.begin());
    if (nearest[first] < 1e-12f) break;
  }
  for (std::size_t i = 0; i < occupied.size(); ++i) {
    result.mapping[occupied[i]] = assignment[i]; result.samples[occupied[i]] = colors[i];
  }
  result.separation.resize(result.centers.size(), std::numeric_limits<float>::max());
  for (std::size_t i = 0; i < result.centers.size(); ++i)
    for (std::size_t j = 0; j < result.centers.size(); ++j) if (i != j)
      result.separation[i] = std::min(result.separation[i], distance(result.centers[i], result.centers[j]));
  return result;
}
std::uint32_t root(std::vector<std::uint32_t>& parents, std::uint32_t i) {
  while (parents[i] != i) { parents[i] = parents[parents[i]]; i = parents[i]; }
  return i;
}
} // namespace

Segmentation segment(const TracePixels& input, const core::ImageTraceIntent& settings,
                     const ImageTraceParallel& run) {
  Segmentation out;
  out.width = input.width; out.height = input.height;
  const auto size = std::size_t(input.width)*input.height;
  out.color_sources = edge_color_sources(input, run);
  const auto source = [&](std::size_t i) { return out.color_sources.empty() ? i : out.color_sources[i]; };
  const auto table = settings.mode == core::ImageTraceMode::color ? palette(input, out.color_sources, settings.colors, run)
                                                               : TracePalette{};
  std::vector<std::uint32_t> pixel_bins(table.mapping.empty() ? 0 : size);
  std::vector<std::uint16_t> codes(size);
  const double threshold = settings.threshold <= .04045 ? settings.threshold/12.92
      : std::pow((settings.threshold+.055)/1.055, 2.4);
  parallel(run, size, [&](std::size_t begin, std::size_t end) {
    for (auto i = begin; i < end; ++i) {
      const auto c = straight(input.rgba[source(i)]);
      if (c[3] <= 0) continue;
      // Keep the authored monochrome threshold on the original luminance;
      // reconstructed plateaus only remove alpha-coverage fragments here.
      const auto luminance_source = settings.mode == core::ImageTraceMode::monochrome
          ? straight(input.rgba[i]) : c;
      const auto color = table.mapping.empty() ? 0u : unsigned(table.mapping[bin(c)]);
      // White suppression follows the assigned palette color, so antialias and
      // near-white samples cannot become independently painted pale islands.
      const bool white = settings.mode == core::ImageTraceMode::monochrome
          ? .2126*luminance_source[0]+.7152*luminance_source[1]+.0722*luminance_source[2] >= threshold
          : !table.colors.empty() && std::ranges::min(table.colors[color]) >= .98;
      if (settings.ignore_white && white) continue;
      const auto alpha = std::min(15u, unsigned(c[3]*16));
      if (!pixel_bins.empty()) pixel_bins[i] = bin(c);
      codes[i] = std::uint16_t(1 + (table.mapping.empty() ? unsigned(white) : color) + (alpha << 8));
    }
  });
  if (!table.mapping.empty()) refine_color_labels(out.width, out.height, pixel_bins, table, codes, run);
  out.labels.resize(size);
  std::vector<std::uint32_t> parents{0};
  for (std::uint32_t y = 0; y < out.height; ++y) for (std::uint32_t x = 0; x < out.width; ++x) {
    const auto i = std::size_t(y)*out.width+x;
    if (!codes[i]) continue;
    auto label = x && codes[i-1] == codes[i] ? out.labels[i-1] : 0;
    const auto upper = y && codes[i-out.width] == codes[i] ? out.labels[i-out.width] : 0;
    if (label && upper) {
      const auto a = root(parents, label), b = root(parents, upper);
      parents[std::max(a, b)] = std::min(a, b);
    } else if (upper) label = upper;
    if (!label) { label = static_cast<std::uint32_t>(parents.size()); parents.push_back(label); }
    out.labels[i] = label;
  }
  // Measure connected islands in native source pixels before admitting output
  // regions or fitting contours. This is an explicit authored filter; zero keeps
  // even one-pixel details. Counters belong to their surrounding compound path.
  std::vector<std::uint32_t> areas;
  if (settings.min_island_area > 1) {
    areas.resize(parents.size());
    for (auto& label : out.labels) if (label) {
      label = root(parents, label);
      ++areas[label];
    }
  }
  std::vector<std::uint32_t> compact(parents.size());
  out.regions.emplace_back();
  for (std::uint32_t y = 0; y < out.height; ++y) for (std::uint32_t x = 0; x < out.width; ++x) {
    const auto i = std::size_t(y)*out.width+x;
    if (!out.labels[i]) continue;
    const auto representative = root(parents, out.labels[i]);
    if (!areas.empty() && areas[representative] < settings.min_island_area) {
      out.labels[i] = 0;
      continue;
    }
    auto& id = compact[representative];
    if (!id) {
      if (out.regions.size() > maximum_regions) {
        out.error = "Image Trace exceeds 65,536 regions. Reduce Colors, increase Minimum Island Area, or use Monochrome; no detail was silently removed.";
        return out;
      }
      id = static_cast<std::uint32_t>(out.regions.size());
      out.regions.push_back({0, x, y, x+1, y+1});
      const auto code = unsigned(codes[i]-1)&255u;
      const auto paint = table.colors.empty() ? std::array<double, 3>{double(code), double(code), double(code)}
                                              : table.colors[code];
      out.regions.back().color = {paint[0], paint[1], paint[2], 1, core::ColorSpace::linear_srgb};
    }
    out.labels[i] = id;
    auto& r = out.regions[id];
    r.left = std::min(r.left, x); r.right = std::max(r.right, x+1);
    r.top = std::min(r.top, y); r.bottom = std::max(r.bottom, y+1);
    auto c = straight(input.rgba[source(i)]);
    if (settings.mode == core::ImageTraceMode::monochrome) c[0] = c[1] = c[2] = ((codes[i]-1)&255) ? 1 : 0;
    r.r += c[0]*c[3]; r.g += c[1]*c[3]; r.b += c[2]*c[3]; r.a += c[3]; ++r.count;
  }
  // Local run thickness limits fitting error around narrow lines and holes.
  // Both sides of a shared boundary use the same bound, independently of area.
  out.thickness.resize(size, 255);
  parallel(run, out.height, [&](std::size_t begin, std::size_t end) {
    for (auto y = begin; y < end; ++y) for (std::size_t x = 0; x < out.width;) {
      const auto start = x;
      const auto id = out.labels[y*out.width+x];
      while (++x < out.width && out.labels[y*out.width+x] == id) {}
      const auto width = std::uint8_t(std::min<std::size_t>(255, x-start));
      for (auto at = start; at < x; ++at) out.thickness[y*out.width+at] = width;
    }
  });
  parallel(run, out.width, [&](std::size_t begin, std::size_t end) {
    for (auto x = begin; x < end; ++x) for (std::size_t y = 0; y < out.height;) {
      const auto start = y;
      const auto id = out.labels[y*out.width+x];
      while (++y < out.height && out.labels[y*out.width+x] == id) {}
      const auto height = std::uint8_t(std::min<std::size_t>(255, y-start));
      for (auto at = start; at < y; ++at) {
        auto& thickness = out.thickness[at*out.width+x];
        thickness = std::min(thickness, height);
      }
    }
  });
  return out;
}
} // namespace vecto::geometry::image_trace_detail
