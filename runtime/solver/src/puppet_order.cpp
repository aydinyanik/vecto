// GAME-012: depth order of a Mesh binding's artwork (see puppet_order.hpp). Moved here
// from Vecto's puppet_plan.cpp (value_on) and raster_warp_item.cpp (stacked_by_depth)
// unchanged in result: tests/puppet_solver_dump.cpp guards the bits.

#include "vecto/core/puppet_order.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace vecto::core {

namespace {

constexpr double kLayers = 128;

bool below(const PuppetStackTriangle& x, const PuppetStackTriangle& y, const PuppetStackRange& range,
           bool one_texture) noexcept {
  if (one_texture) {
    return x.depth < y.depth;
  }
  const double lx = puppet_stack_layer(x.depth, range);
  const double ly = puppet_stack_layer(y.depth, range);
  if (lx != ly) {
    return lx < ly;
  }
  if (x.patch != y.patch) {
    return x.patch < y.patch;
  }
  return x.depth < y.depth;
}

}  // namespace

double puppet_value_at(const PuppetMesh& mesh, std::span<const float> values, Point rest) noexcept {
  // Written as fused multiply-adds: Vecto's build of the original expression
  // (w0·v0 + w1·v1 + w2·v2, and a + (b − a)·t) contracted to exactly these, and an
  // explicit fma rounds the same on every compiler and CPU.
  if (const auto at = mesh.locate(rest)) {
    const auto& corner = mesh.triangles[at->triangle];
    const double v0 = values[corner[0]];
    const double v1 = values[corner[1]];
    const double v2 = values[corner[2]];
    return std::fma(at->weights[2], v2, std::fma(at->weights[0], v0, at->weights[1] * v1));
  }
  if (const auto edge = mesh.nearest_boundary(rest)) {
    const float a = values[edge->a];
    const float b = values[edge->b];
    return std::fma(static_cast<double>(b - a), edge->t, static_cast<double>(a));
  }
  return 0;
}

PuppetStackTriangle puppet_stack_triangle(float a, float b, float c, std::uint32_t patch, std::uint32_t index,
                                          PuppetStackRange& range) noexcept {
  const double d = (static_cast<double>(a) + b + c) / 3;
  range.low = std::min(range.low, d);
  range.high = std::max(range.high, d);
  return {static_cast<float>(d), patch, index};
}

bool puppet_stack_varies(const PuppetStackRange& range) noexcept {
  return range.high - range.low > 1e-6;
}

double puppet_stack_layer(float depth, const PuppetStackRange& range) noexcept {
  return std::min(kLayers - 1,
                  std::floor((static_cast<double>(depth) - range.low) / (range.high - range.low) * kLayers));
}

void puppet_stack_sort(std::span<PuppetStackTriangle> triangles, const PuppetStackRange& range, bool one_texture,
                       std::vector<PuppetStackTriangle>& scratch) {
  // Bottom-up merge sort: stable, so it gives what std::stable_sort gives, but into a
  // buffer the caller keeps warm instead of one allocated per call.
  const std::size_t count = triangles.size();
  scratch.resize(count);
  PuppetStackTriangle* from = triangles.data();
  PuppetStackTriangle* to = scratch.data();
  for (std::size_t width = 1; width < count; width *= 2) {
    for (std::size_t start = 0; start < count; start += 2 * width) {
      const std::size_t middle = std::min(start + width, count);
      const std::size_t end = std::min(start + 2 * width, count);
      std::size_t left = start;
      std::size_t right = middle;
      std::size_t out = start;
      while (left < middle && right < end) {
        // The right run wins only when strictly below: equal keys keep their order.
        if (below(from[right], from[left], range, one_texture)) {
          to[out++] = from[right++];
        } else {
          to[out++] = from[left++];
        }
      }
      while (left < middle) {
        to[out++] = from[left++];
      }
      while (right < end) {
        to[out++] = from[right++];
      }
    }
    std::swap(from, to);
  }
  if (from != triangles.data()) {
    std::copy(from, from + count, triangles.data());
  }
}

}  // namespace vecto::core
