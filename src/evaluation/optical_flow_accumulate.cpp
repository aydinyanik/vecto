#include "optical_flow_accumulate.hpp"
#include "vecto/core/work_pool.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
namespace vecto::core {
namespace {
constexpr float kValid = .5F; // pair consistency below this breaks a trajectory
std::array<float, 2> sample2(const std::vector<float>& field, std::uint32_t width, std::uint32_t height, float x, float y) noexcept {
  x = std::clamp(x, 0.F, float(width - 1)); y = std::clamp(y, 0.F, float(height - 1));
  const auto x0 = std::uint32_t(x), y0 = std::uint32_t(y);
  const auto x1 = std::min(x0 + 1, width - 1), y1 = std::min(y0 + 1, height - 1);
  const float fx = x - float(x0), fy = y - float(y0);
  std::array<float, 2> out{};
  for (std::size_t c = 0; c < 2; ++c) {
    const auto at = [&](std::uint32_t px, std::uint32_t py) { return field[(std::size_t(py) * width + px) * 2 + c]; };
    out[c] = (at(x0, y0) * (1 - fx) + at(x1, y0) * fx) * (1 - fy) + (at(x0, y1) * (1 - fx) + at(x1, y1) * fx) * fy;
  }
  return out;
}
float sample1(const std::vector<float>& field, std::uint32_t width, std::uint32_t height, float x, float y) noexcept {
  x = std::clamp(x, 0.F, float(width - 1)); y = std::clamp(y, 0.F, float(height - 1));
  const auto x0 = std::uint32_t(x), y0 = std::uint32_t(y);
  const auto x1 = std::min(x0 + 1, width - 1), y1 = std::min(y0 + 1, height - 1);
  const float fx = x - float(x0), fy = y - float(y0);
  const auto at = [&](std::uint32_t px, std::uint32_t py) { return field[std::size_t(py) * width + px]; };
  return (at(x0, y0) * (1 - fx) + at(x1, y0) * fx) * (1 - fy) + (at(x0, y1) * (1 - fx) + at(x1, y1) * fx) * fy;
}
bool inside(std::uint32_t width, std::uint32_t height, float x, float y) noexcept {
  return x >= 0 && y >= 0 && x <= float(width - 1) && y <= float(height - 1);
}
} // namespace
float optical_flow_consistency(const std::vector<float>& flow, const std::vector<float>& reverse,
    std::uint32_t width, std::uint32_t height, float x, float y) noexcept {
  const auto a = sample2(flow, width, height, x, y);
  const float qx = x + a[0], qy = y + a[1];
  if (!inside(width, height, qx, qy)) return 0;
  const auto b = sample2(reverse, width, height, qx, qy);
  const float ex = a[0] + b[0], ey = a[1] + b[1];
  const float tolerance = .01F * (a[0] * a[0] + a[1] * a[1] + b[0] * b[0] + b[1] * b[1]) + .5F;
  return std::exp(-(ex * ex + ey * ey) / tolerance);
}
OpticalFlowAccumulation start_optical_flow_accumulation(std::uint32_t width, std::uint32_t height) {
  const auto cells = std::size_t(width) * height;
  return {width, height, std::vector<float>(cells * 2), std::vector<float>(cells * 2),
          std::vector<float>(cells, 1.F), std::vector<float>(cells, 1.F)};
}
void advance_optical_flow_accumulation(OpticalFlowAccumulation& state, const std::vector<float>& step,
    const std::vector<float>& back) {
  const auto width = state.width, height = state.height;
  const auto cells = std::size_t(width) * height;
  if (step.size() != cells * 2 || back.size() != cells * 2 || state.forward.size() != cells * 2)
    throw std::invalid_argument("Optical flow accumulation sizes differ");
  // Forward map: follow each reference pixel's content through this step.
  auto forward = state.forward;
  auto forward_confidence = state.forward_confidence;
  // Rows are independent: each pixel reads the previous state only.
  const auto work = cells * 64;
  parallel_work(height, work, [&](std::size_t row) {
    const auto y = std::uint32_t(row);
    for (std::uint32_t x = 0; x < width; ++x) {
      const auto i = std::size_t(y) * width + x;
      if (state.forward_confidence[i] <= 0) continue; // lost: holds its last displacement
      const float px = float(x) + state.forward[i * 2], py = float(y) + state.forward[i * 2 + 1];
      const float pair = inside(width, height, px, py) ? optical_flow_consistency(step, back, width, height, px, py) : 0.F;
      if (pair < kValid) { forward_confidence[i] = 0; continue; }
      const auto d = sample2(step, width, height, px, py);
      forward[i * 2] += d[0]; forward[i * 2 + 1] += d[1];
      forward_confidence[i] = std::min(state.forward_confidence[i], pair);
    }
  });
  // Inverse map: each current pixel inherits its source pixel's displacement.
  std::vector<float> inverse(cells * 2), inverse_confidence(cells);
  parallel_work(height, work, [&](std::size_t row) {
    const auto y = std::uint32_t(row);
    for (std::uint32_t x = 0; x < width; ++x) {
      const auto i = std::size_t(y) * width + x;
      const float bx = back[i * 2], by = back[i * 2 + 1];
      const float qx = float(x) + bx, qy = float(y) + by;
      const float pair = optical_flow_consistency(back, step, width, height, float(x), float(y));
      const float previous = inside(width, height, qx, qy) ? sample1(state.inverse_confidence, width, height, qx, qy) : 0.F;
      if (pair < kValid || previous <= 0) {
        // Revealed or lost here: hold this location's previous value.
        inverse[i * 2] = state.inverse[i * 2]; inverse[i * 2 + 1] = state.inverse[i * 2 + 1];
        continue;
      }
      const auto e = sample2(state.inverse, width, height, qx, qy);
      inverse[i * 2] = e[0] - bx; inverse[i * 2 + 1] = e[1] - by;
      inverse_confidence[i] = std::min(previous, pair);
    }
  });
  state.forward = std::move(forward); state.forward_confidence = std::move(forward_confidence);
  state.inverse = std::move(inverse); state.inverse_confidence = std::move(inverse_confidence);
}
} // namespace vecto::core
