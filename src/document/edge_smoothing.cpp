#include "vecto/core/edge_smoothing.hpp"
#include "vecto/core/image_intent.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace vecto::core {
std::string_view edge_smoothing_mode_name(EdgeSmoothingMode value) noexcept {
  const auto index = static_cast<std::size_t>(value);
  return index < edge_smoothing_mode_names.size() ? edge_smoothing_mode_names[index] : std::string_view{};
}
std::optional<EdgeSmoothingMode> parse_edge_smoothing_mode(std::string_view value) noexcept {
  for (std::size_t i = 0; i < edge_smoothing_mode_names.size(); ++i)
    if (edge_smoothing_mode_names[i] == value) return static_cast<EdgeSmoothingMode>(i);
  return std::nullopt;
}
bool edge_smoothing_parameter_applies(const EdgeSmoothingSettings& value, std::string_view property) noexcept {
  const bool diffusion = value.mode == EdgeSmoothingMode::coherence_enhancing_diffusion;
  if (property == "edge_smoothing.diffusion_time" || property == "edge_smoothing.noise_scale" ||
      property == "edge_smoothing.integration_scale" || property == "edge_smoothing.coherence") return diffusion;
  if (diffusion) return property == "edge_smoothing.amount";
  return (property != "edge_smoothing.gamma" && property != "edge_smoothing.smoothness") ||
      value.mode == EdgeSmoothingMode::anime_mlaa;
}
void apply_edge_smoothing_patch(EdgeSmoothingSettings& value, const EdgeSmoothingPatch& patch) {
  if (patch.mode) value.mode = *patch.mode;
  for (const auto& field : kEdgeSmoothingParameters)
    if (const auto& edit = patch.*field.patch) value.*field.member = *edit;
}
bool valid_edge_smoothing(const EdgeSmoothingSettings& value) noexcept {
  if (edge_smoothing_mode_name(value.mode).empty()) return false;
  for (const auto& field : kEdgeSmoothingParameters) {
    const auto v = value.*field.member;
    if (!std::isfinite(v) || v < field.minimum || v > field.maximum) return false;
  }
  return true;
}
namespace {
using Pixel = std::array<float, 4>;
float contrast(const Pixel& a, const Pixel& b) noexcept {
  return std::max({std::abs(a[0] - b[0]), std::abs(a[1] - b[1]), std::abs(a[2] - b[2]), std::abs(a[3] - b[3])});
}
// Boundary positions along one line. In-between (filtered) pixels of a transition
// locate the boundary to sub-pixel precision by their coverage of the far colour.
void line_edges(const std::vector<Pixel>& line, std::vector<double>& edges) {
  constexpr float threshold = .08F;
  const auto n = line.size();
  for (std::size_t x = 1; x < n;) {
    if (contrast(line[x], line[x - 1]) <= threshold) { ++x; continue; }
    const auto first = x - 1; auto last = x;
    while (last + 1 < n && last - first < 3 && contrast(line[last + 1], line[last]) > threshold) ++last;
    const auto& a = line[first]; const auto& b = line[last];
    std::size_t channel = 0;
    for (std::size_t c = 1; c < 4; ++c) if (std::abs(b[c] - a[c]) > std::abs(b[channel] - a[channel])) channel = c;
    const double span = b[channel] - a[channel];
    if (std::abs(span) > 1e-6) {
      double position = double(first) + 1;
      for (auto k = first + 1; k < last; ++k) position += std::clamp((b[channel] - line[k][channel]) / span, 0.0, 1.0);
      edges.push_back(position);
    }
    x = last + 1;
  }
}
}  // namespace
std::optional<double> estimate_pixel_size(const ImagePixels& pixels, int x0, int y0, int width, int height) {
  x0 = std::max(0, x0); y0 = std::max(0, y0);
  width = std::min(width, int(pixels.width) - x0); height = std::min(height, int(pixels.height) - y0);
  const int size = std::min(width, height);
  if (size < 8 || pixels.half_rgba.size() < std::size_t(pixels.width) * pixels.height) return std::nullopt;
  const auto at = [&](int x, int y) { return half_to_float_pixel(pixels.half_rgba[std::size_t(y) * pixels.width + std::size_t(x)]); };
  std::vector<double> columns, rows; std::vector<Pixel> line;
  for (int y = y0; y < y0 + height; ++y) {
    line.clear(); for (int x = x0; x < x0 + width; ++x) line.push_back(at(x, y));
    line_edges(line, columns);
  }
  for (int x = x0; x < x0 + width; ++x) {
    line.clear(); for (int y = y0; y < y0 + height; ++y) line.push_back(at(x, y));
    line_edges(line, rows);
  }
  std::vector<const std::vector<double>*> axes;
  for (const auto* edges : {&columns, &rows}) if (edges->size() >= 4) axes.push_back(edges);
  if (axes.empty()) return std::nullopt;
  // Phase coherence of every boundary on a grid of period p (a periodogram). Soft
  // or jittered boundaries lower it more at p/2 than at p, and a multiple of p
  // loses the odd boundaries. All rows count, so jitter averages out.
  std::size_t total = 0; for (const auto* axis : axes) total += axis->size();
  const auto coherence = [&](double period) {
    double score = 0;
    for (const auto* axis : axes) {
      double c = 0, s = 0;
      for (const auto e : *axis) { const double angle = 2 * std::numbers::pi * e / period; c += std::cos(angle); s += std::sin(angle); }
      score += std::hypot(c, s);
    }
    return score / double(total);
  };
  std::vector<std::pair<double, double>> scores;
  for (int i = 150; i <= int(std::floor(size * 50.0)); ++i) scores.emplace_back(i / 100.0, coherence(i / 100.0));
  if (scores.size() < 3) return std::nullopt;
  std::vector<double> values; double top = 0;
  for (const auto& [period, score] : scores) { values.push_back(score); top = std::max(top, score); }
  std::ranges::nth_element(values, values.begin() + std::ptrdiff_t(values.size() / 2));
  // Only a size that clearly stands out from the rest of the range is reported.
  if (top < std::max(.2, 2.5 * values[values.size() / 2])) return std::nullopt;
  double largest = 0;
  for (const auto& [period, score] : scores) if (score >= .85 * top) largest = period;
  std::pair<double, double> best{largest, 0};
  for (const auto& [period, score] : scores)
    if (std::abs(period - largest) <= .1 * largest && score > best.second) best = {period, score};
  return best.first;
}
} // namespace vecto::core
