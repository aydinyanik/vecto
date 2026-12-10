#pragma once
#include "paint_stroke_parallel.hpp"
#include "vecto/core/paint_layer_stroke.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace vecto::core::paint_blur {

inline std::int64_t floor_div(std::int64_t value, std::int64_t divisor) noexcept {
  return value >= 0 ? value / divisor : -((-value + divisor - 1) / divisor);
}

// One box-filter pass of radius r along n elements of C floats, `stride` floats
// apart, with edge values extended. Three passes approximate a gaussian.
template<int C> void box_pass(const float* in, float* out, std::int64_t n, std::int64_t stride, int r) {
  const float scale = 1.F / float(2 * r + 1);
  std::array<float, C> sum{};
  const auto at = [&](std::int64_t i) { return in + std::clamp<std::int64_t>(i, 0, n - 1) * stride; };
  for (std::int64_t i = -r - 1; i < r; ++i)
    for (int c = 0; c < C; ++c) sum[std::size_t(c)] += at(i)[c];
  for (std::int64_t i = 0; i < n; ++i) {
    const float* add = at(i + r);
    const float* drop = at(i - r - 1);
    for (int c = 0; c < C; ++c) {
      sum[std::size_t(c)] += add[c] - drop[c];
      out[i * stride + c] = sum[std::size_t(c)] * scale;
    }
  }
}

// The same pass down the rows of an image `stride` floats wide, for floats
// [first, first + count) of every row: running sums per column keep memory
// access sequential.
inline void box_pass_down(const float* in, float* out, std::int64_t stride, std::int64_t height, std::int64_t first,
                          std::int64_t count, int r) {
  const float scale = 1.F / float(2 * r + 1);
  std::array<float, 256> sum{};
  const auto row = [&](std::int64_t j) { return in + std::clamp<std::int64_t>(j, 0, height - 1) * stride + first; };
  for (std::int64_t j = -r - 1; j < r; ++j) {
    const float* p = row(j);
    for (std::int64_t k = 0; k < count; ++k) sum[std::size_t(k)] += p[k];
  }
  for (std::int64_t j = 0; j < height; ++j) {
    const float* add = row(j + r);
    const float* drop = row(j - r - 1);
    float* o = out + j * stride + first;
    for (std::int64_t k = 0; k < count; ++k) {
      sum[std::size_t(k)] += add[k] - drop[k];
      o[k] = sum[std::size_t(k)] * scale;
    }
  }
}

// Blurs C-channel source pixels around `rect` (inclusive layer pixels) with
// gaussian `sigma` (layer pixels) into `field`. Large blurs run on a grid coarse
// enough that each pass stays at least two cells wide, upsampled bilinearly by
// PaintBlurField::at. Blocks of cells blur in cache: each reads its source once,
// with the halo three passes need, and runs all six passes before writing its
// cells; whole-image passes would stream the area through memory six times.
// `read(x0, y, count, out)` writes count * C floats of source row y.
template<int C, class Reader>
void blur(const std::array<std::int64_t, 4>& rect, double sigma, PaintBlurField& field, const Reader& read) {
  sigma = std::max(sigma, .25);
  int factor = 1;
  while (factor < 16 && sigma / (factor * 2) >= 2) factor *= 2;
  const double s = sigma / factor;
  const int r = std::max(1, int(std::lround(std::sqrt(4 * s * s + 1) / 2 - .5)));
  // Cells under the rect plus one for bilinear lookups.
  field.factor = factor;
  field.channels = C;
  field.x0 = floor_div(rect[0], factor) - 1;
  field.y0 = floor_div(rect[1], factor) - 1;
  field.width = floor_div(rect[2], factor) + 2 - field.x0;
  field.height = floor_div(rect[3], factor) + 2 - field.y0;
  field.values.resize(std::size_t(field.width * field.height * C));
  constexpr std::int64_t kBlock = 64;
  const std::int64_t halo = 3 * r + 1;
  const auto columns = (field.width + kBlock - 1) / kBlock, rows = (field.height + kBlock - 1) / kBlock;
  // On a coarse grid, average the source into cells once, row-parallel, so the
  // blocks' halos re-read cells rather than whole source rows.
  thread_local std::vector<float> grid;
  auto& cells_grid = grid;
  const auto gx0 = field.x0 - halo, gy0 = field.y0 - halo;
  const auto gw = field.width + 2 * halo, gh = field.height + 2 * halo;
  if (factor > 1) {
    cells_grid.assign(std::size_t(gw * gh * C), 0.F);
    const float scale = 1.F / float(factor * factor);
    paint_stroke_parallel(std::size_t(gh), std::size_t(gw * gh) * std::size_t(factor * factor), [&](std::size_t j) {
      thread_local std::vector<float> line;
      line.resize(std::size_t(gw * factor * C));
      float* cells = cells_grid.data() + j * std::size_t(gw) * C;
      for (int k = 0; k < factor; ++k) {
        read(gx0 * factor, (gy0 + std::int64_t(j)) * factor + k, gw * factor, line.data());
        for (std::int64_t x = 0; x < gw * factor; ++x)
          for (std::size_t c = 0; c < C; ++c) cells[std::size_t(x / factor) * C + c] += line[std::size_t(x) * C + c];
      }
      for (std::int64_t i = 0; i < gw * C; ++i) cells[i] *= scale;
    });
  }
  const auto area = std::size_t(field.width * field.height);
  paint_stroke_parallel(std::size_t(columns * rows), area * C, [&](std::size_t index) {
    // Each lane's own scratch.
    thread_local std::vector<float> in, out;
    const auto bx = std::int64_t(index) % columns, by = std::int64_t(index) / columns;
    const auto cx0 = field.x0 + bx * kBlock, cy0 = field.y0 + by * kBlock;
    const auto bw = std::min(kBlock, field.width - bx * kBlock), bh = std::min(kBlock, field.height - by * kBlock);
    const auto iw = bw + 2 * halo, ih = bh + 2 * halo;
    in.resize(std::size_t(iw * ih * C));
    out.resize(in.size());
    for (std::int64_t j = 0; j < ih; ++j) {
      float* cells = in.data() + j * iw * C;
      const auto cy = cy0 - halo + j;
      if (factor == 1) read(cx0 - halo, cy, iw, cells);
      else std::copy_n(cells_grid.data() + ((cy - gy0) * gw + (cx0 - halo - gx0)) * C, std::size_t(iw) * C, cells);
    }
    for (std::int64_t j = 0; j < ih; ++j) {
      float* a = in.data() + j * iw * C;
      float* b = out.data() + j * iw * C;
      box_pass<C>(a, b, iw, C, r);
      box_pass<C>(b, a, iw, C, r);
      box_pass<C>(a, b, iw, C, r);
    }
    // Only the block's own columns need the vertical passes.
    for (std::int64_t first = halo * C; first < (halo + bw) * C; first += 256) {
      const auto count = std::min<std::int64_t>(256, (halo + bw) * C - first);
      box_pass_down(out.data(), in.data(), iw * C, ih, first, count, r);
      box_pass_down(in.data(), out.data(), iw * C, ih, first, count, r);
      box_pass_down(out.data(), in.data(), iw * C, ih, first, count, r);
    }
    for (std::int64_t j = 0; j < bh; ++j)
      std::copy_n(in.data() + ((j + halo) * iw + halo) * C, std::size_t(bw) * C,
                  field.values.data() + ((by * kBlock + j) * field.width + bx * kBlock) * C);
  });
}

}  // namespace vecto::core::paint_blur
