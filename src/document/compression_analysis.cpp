#include "vecto/core/compression_analysis.hpp"
#include "vecto/core/image_intent.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <tuple>
#include <vector>

namespace vecto::core {
namespace {
constexpr float kLevel = 1.0f / 255.0f;
constexpr float kMissing = std::numeric_limits<float>::quiet_NaN();
// Encoded (display) tone of every half-float value, so measuring a frame costs
// one lookup per channel instead of a power function.
const std::vector<float>& encoded_tones() {
  static const std::vector<float> table = [] {
    std::vector<float> result(65536);
    for (std::size_t bits = 0; bits < result.size(); ++bits) {
      const float v = half_to_float(static_cast<std::uint16_t>(bits));
      result[bits] = !std::isfinite(v) || v <= 0 ? 0.0f
          : v <= 0.0031308f ? 12.92f * v : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
    }
    return result;
  }();
  return table;
}
// One encoded channel, or BT.601 luma as codecs quantize it; partly covered
// pixels are missing.
struct Plane final {
  int width{}, height{};
  std::vector<float> values;
};
constexpr int kLuma = 3;
void fill(Plane& plane, const ImagePixels& pixels, int channel) {
  const auto& tone = encoded_tones();
  plane.width = int(pixels.width); plane.height = int(pixels.height);
  plane.values.resize(pixels.half_rgba.size());
  for (std::size_t i = 0; i < pixels.half_rgba.size(); ++i) {
    const auto& p = pixels.half_rgba[i];
    plane.values[i] = half_to_float(p[3]) < 0.99f ? kMissing
        : channel == kLuma ? 0.299f * tone[p[0]] + 0.587f * tone[p[1]] + 0.114f * tone[p[2]] : tone[p[std::size_t(channel)]];
  }
}
// One measuring direction: `i` runs along the axis, `line` across it.
struct Axis final {
  const Plane& image;
  bool vertical{};
  int length() const { return vertical ? image.height : image.width; }
  int lines() const { return vertical ? image.width : image.height; }
  int stride() const { return std::max(1, lines() / 1024); }
  float at(int i, int line) const {
    return image.values[vertical ? std::size_t(i) * image.width + line : std::size_t(line) * image.width + i];
  }
};
// The step into pixel i (an edge at coordinate i) minus the trend of its
// neighbours, the quantity Compression Cleanup removes at block edges.
struct Step final { float step, excess; bool flat_sides; };
std::optional<Step> step_at(const Axis& axis, int i, int line) {
  const float y0 = axis.at(i - 2, line), y1 = axis.at(i - 1, line), y2 = axis.at(i, line), y3 = axis.at(i + 1, line);
  if (!std::isfinite(y0 + y1 + y2 + y3)) return std::nullopt;
  const float d = y2 - y1;
  return Step{d, std::abs(d - 0.5f * ((y1 - y0) + (y3 - y2))), std::abs(y1 - y0) < 0.02f && std::abs(y3 - y2) < 0.02f};
}
// Mean excess step at every edge coordinate; strong edges are content, not blocks.
std::vector<double> profile(const Axis& axis) {
  std::vector<double> sum(std::size_t(axis.length()), 0.0), count(sum.size(), 0.0);
  for (int line = 0; line < axis.lines(); line += axis.stride())
    for (int i = 2; i + 1 < axis.length(); ++i)
      if (const auto s = step_at(axis, i, line); s && std::abs(s->step) < 0.15f) { sum[std::size_t(i)] += s->excess; ++count[std::size_t(i)]; }
  for (std::size_t i = 0; i < sum.size(); ++i) sum[i] = count[i] > 0 ? sum[i] / count[i] : -1.0;
  return sum;
}
struct Grid final { int size{}, phase{}; double contrast{1}, edge{}; };
bool on_grid(int i, int size, int phase) { return ((i - phase) % size + size) % size == 0; }
Grid measure(const std::vector<double>& e, int size, int phase) {
  double on = 0, off = 0; int ons = 0, offs = 0;
  for (int i = 2; i + 1 < int(e.size()); ++i) {
    if (e[std::size_t(i)] < 0) continue;
    if (on_grid(i, size, phase)) { on += e[std::size_t(i)]; ++ons; } else { off += e[std::size_t(i)]; ++offs; }
  }
  if (ons < 4 || offs < 4) return {size, phase};
  on /= ons; off /= offs;
  return {size, phase, (on + 1e-6) / (off + 1e-6), on - off};
}
Grid best_phase(const std::vector<double>& e, int size) {
  Grid best{size};
  for (int phase = 0; phase < size; ++phase)
    if (const auto g = measure(e, size, phase); g.contrast > best.contrast) best = g;
  return best;
}
// A grid's multiples share its edges and can score higher, so the smallest
// divisor whose own edges stand out nearly as much wins.
Grid best_grid(const std::vector<double>& e) {
  Grid best;
  for (int size = 4; size <= 32; ++size)
    if (const auto g = best_phase(e, size); g.contrast > best.contrast) best = g;
  for (int size = 4; size < best.size; ++size)
    if (best.size % size == 0)
      if (const auto g = measure(e, size, best.phase % size); g.contrast >= 0.75 * best.contrast) return g;
  return best;
}
bool visible(const Grid& g) { return g.size > 0 && g.contrast >= 1.3 && g.edge > 0.25 * kLevel; }
float percentile(std::vector<float> values, double fraction) {
  if (values.empty()) return 0;
  const auto n = std::min(values.size() - 1, std::size_t(fraction * double(values.size())));
  std::nth_element(values.begin(), values.begin() + std::ptrdiff_t(n), values.end());
  return values[n];
}
// Fraction of smooth-area steps of one to six levels between flat runs,
// as in a quantized gradient. Block edges are excluded. Channels are measured
// separately: their steps fall at different places along a gradient.
double banding_ratio(const Axis& axis, const Grid& grid) {
  int bands = 0, smooth = 0;
  for (int line = 0; line < axis.lines(); line += axis.stride())
    for (int i = 5; i + 5 < axis.length(); ++i) {
      if (grid.size > 0 && on_grid(i, grid.size, grid.phase)) continue;
      const float d = std::abs(axis.at(i, line) - axis.at(i - 1, line));
      if (!std::isfinite(d) || d >= 7 * kLevel) continue;
      ++smooth;
      if (d < 0.2f * kLevel || d > 6.5f * kLevel) continue;
      bool flat = true;
      for (int k = 1; k <= 4 && flat; ++k)
        flat = std::abs(axis.at(i - k, line) - axis.at(i - k - 1, line)) < 0.05f * kLevel &&
               std::abs(axis.at(i + k, line) - axis.at(i + k - 1, line)) < 0.05f * kLevel;
      bands += flat;
    }
  return smooth > 1000 ? double(bands) / smooth : 0.0;
}
double wrap(double offset, double size) {
  offset = std::fmod(offset, size);
  if (offset > 0.5 * size) offset -= size;
  if (offset <= -0.5 * size) offset += size;
  return offset;
}
} // namespace
std::optional<CompressionBlockOrigin> compression_block_origin(const ImagePixels& pixels) noexcept {
  double width = pixels.source_width ? pixels.source_width : pixels.width;
  double height = pixels.source_height ? pixels.source_height : pixels.height;
  const int orientation = pixels.orientation;
  if (orientation >= 5 && orientation <= 8) std::swap(width, height);
  if (!(width > 0) || !(height > 0)) return std::nullopt;
  CompressionBlockOrigin result{width, height};
  if (orientation == 2 || orientation == 3 || orientation == 6 || orientation == 7) result.phase_x = width;
  if (orientation == 3 || orientation == 4 || orientation == 7 || orientation == 8) result.phase_y = height;
  return result;
}
std::optional<CompressionEstimate> estimate_compression_cleanup(const ImagePixels& pixels) {
  const auto origin = compression_block_origin(pixels);
  if (!origin || pixels.width < 32 || pixels.height < 32 ||
      pixels.half_rgba.size() != std::size_t(pixels.width) * pixels.height) return std::nullopt;
  Plane image; fill(image, pixels, kLuma);
  const Axis across{image, false}, down{image, true};
  const auto ex = profile(across), ey = profile(down);
  auto gx = best_grid(ex), gy = best_grid(ey);
  const bool fx = visible(gx), fy = visible(gy);
  // One Block Size serves both axes: the smaller when the other axis also shows it.
  int size = fx ? gx.size : fy ? gy.size : 8;
  if (fx && fy && gx.size != gy.size) {
    const auto& large = gx.size > gy.size ? ex : ey;
    const auto& large_grid = gx.size > gy.size ? gx : gy;
    const int small = std::min(gx.size, gy.size);
    size = best_phase(large, small).contrast >= 0.75 * large_grid.contrast ? small
        : (gx.contrast >= gy.contrast ? gx.size : gy.size);
  }
  if (fx && gx.size != size) gx = best_phase(ex, size);
  if (fy && gy.size != size) gy = best_phase(ey, size);
  CompressionEstimate result;
  result.grid_found = fx || fy;
  result.grid_contrast = std::max(fx ? gx.contrast : 1.0, fy ? gy.contrast : 1.0);
  // Decoded pixels may be a scaled proxy of the encoded source.
  const double scale_x = origin->width / pixels.width, scale_y = origin->height / pixels.height;
  const double block = std::clamp(size * scale_x, 4.0, 64.0);
  auto& s = result.settings;
  s.block_size = block;
  s.offset_x = fx ? wrap(gx.phase * scale_x - origin->phase_x, block) : 0.0;
  s.offset_y = fy ? wrap(gy.phase * scale_y - origin->phase_y, block) : 0.0;
  // Edge Threshold covers nine in ten block-edge steps between flat sides.
  std::vector<float> steps;
  for (const auto& [axis, grid, found] : {std::tuple{across, gx, fx}, std::tuple{down, gy, fy}}) {
    if (!found) continue;
    for (int line = 0; line < axis.lines(); line += axis.stride())
      for (int i = grid.phase; i + 1 < axis.length(); i += grid.size)
        if (const auto st = i >= 2 ? step_at(axis, i, line) : std::nullopt; st && st->flat_sides && std::abs(st->step) < 0.15f)
          steps.push_back(st->excess);
  }
  const float coarse = percentile(steps, 0.9);
  s.edge_threshold = result.grid_found ? std::clamp(1.25 * coarse, 0.02, 0.35) : 0.02;
  // Coarse quantization rings as much as it blocks. A codec's own deblocking
  // hides the step sizes, but not the grid's contrast.
  s.dering = result.grid_found ? std::clamp(std::max<double>((coarse - 2 * kLevel) / (8 * kLevel),
      result.grid_contrast - 1.2), 0.25, 1.0) : 0.0;
  double bands = 0;
  for (int channel = 0; channel < 3; ++channel) {
    fill(image, pixels, channel);
    bands = std::max({bands, banding_ratio(across, fx ? gx : Grid{}), banding_ratio(down, fy ? gy : Grid{})});
  }
  result.banding = bands > 0.01;
  s.deband = result.banding ? std::clamp(bands * 10, 0.3, 1.0) : 0.0;
  return result;
}
} // namespace vecto::core
