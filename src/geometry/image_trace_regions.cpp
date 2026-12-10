#include "image_trace_color.hpp"

namespace vecto::geometry::image_trace_detail {
void refine_color_labels(std::uint32_t width, std::uint32_t height,
    std::span<const std::uint32_t> pixel_bins, const TracePalette& palette,
    std::vector<std::uint16_t>& codes, const ImageTraceParallel& run) {
  if (palette.centers.size() < 2) return;
  const auto color = [](std::uint16_t code) { return (unsigned(code)-1)&255u; };
  // Edge-weighted Potts refinement: resolve uncertain palette assignments using
  // spatial support, rather than emitting every quantization speck as a region.
  // The data margin protects confidently distinct colors, even a one-pixel ring.
  // There is no component-size term or area-based removal pass.
  for (unsigned sweep = 0; sweep < 2; ++sweep) for (unsigned parity = 0; parity < 2; ++parity) {
    parallel(run, height, [&](std::size_t begin, std::size_t end) {
      for (auto y = begin; y < end; ++y) for (std::size_t x = (y+parity)%2; x < width; x += 2) {
        const auto i = y*width+x;
        const auto current = codes[i];
        if (!current) continue;
        std::array<std::size_t, 4> neighbor{};
        std::size_t count{};
        if (x) neighbor[count++] = i-1;
        if (x+1 < width) neighbor[count++] = i+1;
        if (y) neighbor[count++] = i-width;
        if (y+1 < height) neighbor[count++] = i+width;
        bool uniform = true;
        for (std::size_t j = 0; j < count; ++j) uniform = uniform && codes[neighbor[j]] == current;
        if (uniform) continue;
        const auto sample = palette.samples[pixel_bins[i]];
        const auto original = palette.mapping[pixel_bins[i]];
        const auto separation = std::max(1e-8F, palette.separation[original]);
        const auto nearest = distance(sample, palette.centers[original]);
        const auto lambda = .12F*separation;
        std::array<float, 4> affinity{};
        for (std::size_t j = 0; j < count; ++j) {
          const auto code = codes[neighbor[j]];
          if (!code || ((code-1)>>8) != ((current-1)>>8)) continue;
          const auto radius = .12F*std::min(separation, palette.separation[color(code)]);
          const auto contrast = distance(sample, palette.samples[pixel_bins[neighbor[j]]]);
          const auto ratio = contrast/std::max(1e-8F, radius);
          affinity[j] = 1/((1+ratio)*(1+ratio));
        }
        const auto energy = [&](std::uint16_t code) {
          auto value = distance(sample, palette.centers[color(code)]);
          for (std::size_t j = 0; j < count; ++j)
            if (codes[neighbor[j]] != code) value += lambda*affinity[j];
          return value;
        };
        auto chosen = current;
        auto best = energy(current);
        for (std::size_t j = 0; j < count; ++j) {
          const auto candidate = codes[neighbor[j]];
          if (!candidate || candidate == current || ((candidate-1)>>8) != ((current-1)>>8)) continue;
          if (distance(sample, palette.centers[color(candidate)]) > nearest+.12F*separation) continue;
          const auto proposed = energy(candidate);
          if (proposed+1e-12F < best) { best = proposed; chosen = candidate; }
        }
        codes[i] = chosen;
      }
    });
    // A scheduler joins each range before returning. Four-neighbor red/black
    // updates read only the opposite parity: deterministic, with no data races.
  }
}
} // namespace vecto::geometry::image_trace_detail
