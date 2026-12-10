#include "pixel_selection_distance.hpp"

#include "vecto/core/work_pool.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace vecto::core::detail {
namespace {

constexpr int kLineBand = 64;  // grid lines per work item
constexpr double kFar = 1e20;  // squared distance of a line without features

std::size_t cells(int width, int height) { return std::size_t(width) * std::size_t(height); }

// Lower envelope of parabolas rooted at each sample: d[q] = min_p (q - p)^2 + f[p].
void distance_line(const std::vector<double>& f, std::vector<double>& d, std::vector<int>& v, std::vector<double>& z) {
  const int n = int(f.size());
  int k = 0;
  v[0] = 0;
  z[0] = -std::numeric_limits<double>::infinity();
  z[1] = std::numeric_limits<double>::infinity();
  for (int q = 1; q < n; ++q) {
    if (f[std::size_t(q)] >= kFar) continue;
    while (true) {
      const int p = v[std::size_t(k)];
      if (f[std::size_t(p)] >= kFar) {
        // Only far samples so far: the first real sample replaces them.
        v[std::size_t(k)] = q;
        break;
      }
      const double s = ((f[std::size_t(q)] + double(q) * q) - (f[std::size_t(p)] + double(p) * p)) / (2.0 * (q - p));
      // z[0] is -infinity, so the first parabola is never removed here.
      if (s <= z[std::size_t(k)]) {
        --k;
        continue;
      }
      ++k;
      v[std::size_t(k)] = q;
      z[std::size_t(k)] = s;
      break;
    }
    z[std::size_t(k) + 1] = std::numeric_limits<double>::infinity();
  }
  k = 0;
  for (int q = 0; q < n; ++q) {
    while (z[std::size_t(k) + 1] < q) ++k;
    const int p = v[std::size_t(k)];
    d[std::size_t(q)] = f[std::size_t(p)] >= kFar ? kFar : double(q - p) * (q - p) + f[std::size_t(p)];
  }
}

// Runs `line(index, values)` over every column (axis 1) or row (axis 0) of the
// grid, gathering each line into a scratch buffer and scattering it back.
template <class Line>
void for_each_line(std::vector<float>& grid, int width, int height, int axis, std::stop_token stop, Line&& line) {
  const int lines = axis ? width : height;
  const int length = axis ? height : width;
  const auto bands = std::size_t((lines + kLineBand - 1) / kLineBand);
  parallel_work(bands, cells(width, height), [&](std::size_t band) {
    if (stop.stop_requested()) return;
    const int first = int(band) * kLineBand;
    const int count = std::min(lines, first + kLineBand) - first;
    if (!axis) {
      std::vector<double> values(static_cast<std::size_t>(length));
      for (int index = first; index < first + count; ++index) {
        float* row = grid.data() + std::size_t(index) * std::size_t(width);
        std::copy_n(row, length, values.begin());
        line(values);
        std::transform(values.begin(), values.end(), row, [](double v) { return float(v); });
      }
      return;
    }
    // Columns: gather the band row by row, so each grid row is read and written
    // once as a contiguous run instead of striding a cache line per value.
    std::vector<std::vector<double>> columns(static_cast<std::size_t>(count),
                                             std::vector<double>(static_cast<std::size_t>(length)));
    for (int i = 0; i < length; ++i) {
      const float* row = grid.data() + std::size_t(i) * std::size_t(width) + std::size_t(first);
      for (int c = 0; c < count; ++c) columns[std::size_t(c)][std::size_t(i)] = row[c];
    }
    for (auto& values : columns) line(values);
    for (int i = 0; i < length; ++i) {
      float* row = grid.data() + std::size_t(i) * std::size_t(width) + std::size_t(first);
      for (int c = 0; c < count; ++c) row[c] = float(columns[std::size_t(c)][std::size_t(i)]);
    }
  });
  if (stop.stop_requested()) check_pixel_selection_work({}, stop);
}

std::uint8_t byte(double value) { return static_cast<std::uint8_t>(std::clamp(std::lround(value * 255.0), 0L, 255L)); }

}  // namespace

std::vector<float> squared_feature_distance(const std::vector<std::uint8_t>& feature, int width, int height,
                                            std::stop_token stop) {
  std::vector<float> grid(cells(width, height));
  for (std::size_t i = 0; i < grid.size(); ++i) grid[i] = feature[i] ? 0.F : float(kFar);
  for (int axis = 1; axis >= 0; --axis) {
    for_each_line(grid, width, height, axis, stop, [](std::vector<double>& values) {
      // Scratch reused by each worker thread across lines.
      thread_local std::vector<double> out, z;
      thread_local std::vector<int> v;
      const auto n = values.size();
      out.resize(n);
      z.resize(n + 1);
      v.resize(n);
      distance_line(values, out, v, z);
      std::copy(out.begin(), out.begin() + std::ptrdiff_t(n), values.begin());
    });
  }
  return grid;
}

void box_blur(std::vector<float>& values, int width, int height, int radius, int passes, std::stop_token stop) {
  if (radius <= 0) return;
  const double scale = 1.0 / (2 * radius + 1);
  for (int pass = 0; pass < passes; ++pass) {
    for (int axis = 0; axis < 2; ++axis) {
      for_each_line(values, width, height, axis, stop, [&](std::vector<double>& line) {
        // A sliding window over a copy of the line.
        thread_local std::vector<double> source;
        const int n = int(line.size());
        source.assign(line.begin(), line.end());
        double sum = 0;
        for (int i = 0; i < std::min(n, radius); ++i) sum += source[std::size_t(i)];
        for (int i = 0; i < n; ++i) {
          if (i + radius < n) sum += source[std::size_t(i + radius)];
          line[std::size_t(i)] = sum * scale;
          if (i - radius >= 0) sum -= source[std::size_t(i - radius)];
        }
      });
    }
  }
}

PixelMask refine_by_distance(const PixelMask& mask, PixelSelectionRefine kind, int radius, PixelRect domain,
                             std::stop_token stop) {
  if (mask.empty() || radius <= 0) return mask;
  const int margin = kind == PixelSelectionRefine::feather ? 3 * radius
                     : kind == PixelSelectionRefine::shrink ? 1
                     : kind == PixelSelectionRefine::border ? radius / 2 + 2
                                                            : radius + 2;
  const auto b = mask.bounds();
  const PixelRect r{b.x - margin, b.y - margin, b.width + 2 * margin, b.height + 2 * margin};
  check_pixel_selection_work(r, stop);
  const int w = r.width, h = r.height;
  std::vector<float> coverage(cells(w, h));
  // The mask's rows sit inside the margin: copy them, the margin stays zero.
  const auto source = mask.coverage();
  parallel_work(std::size_t(b.height), cells(w, h), [&](std::size_t row) {
    const auto* in = source.data() + row * std::size_t(b.width);
    auto* out = coverage.data() + (row + std::size_t(margin)) * std::size_t(w) + std::size_t(margin);
    for (int x = 0; x < b.width; ++x) out[x] = in[x] / 255.F;
  });
  std::vector<std::uint8_t> out(cells(w, h));
  const auto finish = [&](auto value) {
    parallel_work(std::size_t(h), cells(w, h), [&](std::size_t row) {
      for (int x = 0; x < w; ++x) {
        const auto i = row * std::size_t(w) + std::size_t(x);
        out[i] = byte(value(i));
      }
    });
    check_pixel_selection_work(r, stop);
    return PixelMask{r, std::move(out), stop};
  };

  if (kind == PixelSelectionRefine::feather) {
    box_blur(coverage, w, h, radius, 3, stop);
    return finish([&](std::size_t i) { return double(coverage[i]); });
  }
  if (kind == PixelSelectionRefine::smooth) {
    // A tent of support `radius`, then back to an antialiased outline: the
    // majority of the neighborhood decides each pixel, and corners round.
    const int half = std::max(1, radius / 2);
    box_blur(coverage, w, h, half, 2, stop);
    const double slope = 2.0 * half + 1.0;
    return finish([&](std::size_t i) { return std::clamp((coverage[i] - .5) * slope + .5, 0.0, 1.0); });
  }

  std::vector<std::uint8_t> inside(cells(w, h)), outside(cells(w, h));
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const auto i = std::size_t(y) * std::size_t(w) + std::size_t(x);
      const bool selected = coverage[i] >= .5F;
      inside[i] = selected;
      // Shrink keeps edges that touch the domain boundary where they are.
      const bool counted = domain.empty() || domain.contains(r.x + x, r.y + y);
      outside[i] = !selected && (kind != PixelSelectionRefine::shrink || counted);
    }
  }
  if (kind == PixelSelectionRefine::grow) {
    const auto to_inside = squared_feature_distance(inside, w, h, stop);
    return finish([&](std::size_t i) {
      return std::max(double(coverage[i]), std::clamp(radius + 1.0 - std::sqrt(double(to_inside[i])), 0.0, 1.0));
    });
  }
  const auto to_outside = squared_feature_distance(outside, w, h, stop);
  if (kind == PixelSelectionRefine::shrink) {
    return finish([&](std::size_t i) {
      return std::min(double(coverage[i]), std::clamp(std::sqrt(double(to_outside[i])) - radius, 0.0, 1.0));
    });
  }
  // Border: a band `radius` wide centered on the 50% outline.
  const auto to_inside = squared_feature_distance(inside, w, h, stop);
  return finish([&](std::size_t i) {
    const double distance = inside[i] ? std::sqrt(double(to_outside[i])) - .5 : std::sqrt(double(to_inside[i])) - .5;
    return std::clamp(radius / 2.0 + .5 - distance, 0.0, 1.0);
  });
}

}  // namespace vecto::core::detail
