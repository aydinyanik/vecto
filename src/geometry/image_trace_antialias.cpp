#include "image_trace_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <utility>

namespace vecto::geometry::image_trace_detail {
std::vector<std::uint32_t> edge_color_sources(const TracePixels& input,
                                              const ImageTraceParallel& run) {
  std::vector<std::uint32_t> sources(input.rgba.size());
  std::iota(sources.begin(), sources.end(), 0u);
  // An antialiased edge sample is a mixture of TWO locally constant colors,
  // not a third painted region. Require stable plateaus on both sides and a
  // collinear premultiplied-RGBA mixture. Isolated details and genuine third
  // colors fail this test, regardless of their area.
  constexpr std::array<std::array<int, 2>, 4> directions{{{1, 0}, {0, 1}, {1, 1}, {1, -1}}};
  const auto distance = [](const auto& a, const auto& b) {
    double d{};
    for (unsigned k = 0; k < 4; ++k) { const auto delta = double(a[k])-b[k]; d += delta*delta; }
    return d;
  };
  parallel(run, input.height, [&](std::size_t begin, std::size_t end) {
    for (auto y = begin; y < end; ++y) for (unsigned x = 0; x < input.width; ++x) {
      const auto index = y*input.width+x;
      const auto& pixel = input.rgba[index];
      if (x && y && x+1 < input.width && y+1 < input.height &&
          pixel == input.rgba[index-1] && pixel == input.rgba[index+1] &&
          pixel == input.rgba[index-input.width] && pixel == input.rgba[index+input.width]) continue;
      double best_contrast{};
      for (const auto& direction : directions) {
        const auto dx = direction[0], dy = direction[1];
        const auto inside = [&](int n) {
          const auto px = int(x)+n*dx, py = int(y)+n*dy;
          return px >= 0 && py >= 0 && px < int(input.width) && py < int(input.height);
        };
        if (!inside(-2) || !inside(2)) continue;
        const auto at = [&](int n) { return std::size_t(int(y)+n*dy)*input.width+std::size_t(int(x)+n*dx); };
        // Oblique antialiasing can occupy both immediately adjacent samples.
        // Look for the nearest stable plateau, rather than registering every
        // surviving gray/color fringe as a separate palette entry and path.
        const auto plateau = [&](int sign) {
          auto selected = at(sign);
          auto stability = distance(input.rgba[selected], input.rgba[at(2*sign)]);
          if (inside(3*sign)) {
            const auto farther = distance(input.rgba[at(2*sign)], input.rgba[at(3*sign)]);
            if (farther < stability) { selected = at(2*sign); stability = farther; }
          }
          return std::pair{selected, stability};
        };
        const auto [a, left_stability] = plateau(-1);
        const auto [b, right_stability] = plateau(1);
        const auto& left = input.rgba[a];
        const auto& right = input.rgba[b];
        const auto contrast = distance(left, right);
        if (contrast <= std::max(1e-5, best_contrast) ||
            left_stability > contrast*.0004 || right_stability > contrast*.0004) continue;
        double projection{};
        for (unsigned k = 0; k < 4; ++k)
          projection += (double(pixel[k])-left[k])*(double(right[k])-left[k]);
        const auto coverage = projection/contrast;
        if (coverage <= 1e-6 || coverage >= 1-1e-6) continue;
        double residual{};
        for (unsigned k = 0; k < 4; ++k) {
          const auto error = pixel[k]-(left[k]+coverage*(double(right[k])-left[k]));
          residual += error*error;
        }
        if (residual > contrast*.0004) continue;
        best_contrast = contrast;
        sources[index] = static_cast<std::uint32_t>(coverage < .5 ? a : b);
      }
    }
  });
  return sources;
}
} // namespace vecto::geometry::image_trace_detail
