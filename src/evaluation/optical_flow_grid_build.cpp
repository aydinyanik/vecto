#include "optical_flow_grid_build.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace vecto::core {
namespace {
// Bilinear read of a two-channel per-pixel field (pixel centers on integers).
std::array<float, 2> sample(const std::vector<float>& field, std::uint32_t width, std::uint32_t height, float x, float y) {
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
float luma_at(const OpticalFlowLuma& luma, float x, float y) {
  x = std::clamp(x, 0.F, float(luma.width - 1)); y = std::clamp(y, 0.F, float(luma.height - 1));
  const auto x0 = std::uint32_t(x), y0 = std::uint32_t(y);
  const auto x1 = std::min(x0 + 1, luma.width - 1), y1 = std::min(y0 + 1, luma.height - 1);
  const float fx = x - float(x0), fy = y - float(y0);
  const auto at = [&](std::uint32_t px, std::uint32_t py) { return float(luma.bytes[std::size_t(py) * luma.width + px]); };
  return (at(x0, y0) * (1 - fx) + at(x1, y0) * fx) * (1 - fy) + (at(x0, y1) * (1 - fx) + at(x1, y1) * fx) * fy;
}
float median(std::vector<float>& values) {
  if (values.empty()) return 0;
  const auto middle = values.begin() + std::ptrdiff_t(values.size() / 2);
  std::nth_element(values.begin(), middle, values.end());
  return *middle;
}
// Confidence-weighted similarity fit with Huber reweighting (outliers are the
// independently moving foreground, not the camera).
std::array<float, 6> fit_similarity(std::uint32_t width, std::uint32_t height, const std::vector<float>& motion,
    const std::vector<std::uint8_t>& confidence, std::array<float, 2> translation) {
  struct Cell { float x, y, dx, dy, weight; };
  std::vector<Cell> cells;
  for (std::uint32_t y = 0; y < height; y += 2)
    for (std::uint32_t x = 0; x < width; x += 2) {
      const auto i = std::size_t(y) * width + x;
      if (confidence[i] >= 128)
        cells.push_back({float(x) + .5F, float(y) + .5F, motion[i * 2], motion[i * 2 + 1], 1});
    }
  std::array<float, 6> model{0, 0, translation[0], translation[1], float(width) * .5F, float(height) * .5F};
  if (cells.size() < 8) return model;
  for (int iteration = 0; iteration < 4; ++iteration) {
    double total{}, mx{}, my{}, tx{}, ty{};
    for (const auto& cell : cells) { total += cell.weight; mx += cell.weight * cell.x; my += cell.weight * cell.y; tx += cell.weight * cell.dx; ty += cell.weight * cell.dy; }
    if (total <= 0) break;
    mx /= total; my /= total; tx /= total; ty /= total;
    double numerator_a{}, numerator_b{}, denominator{};
    for (const auto& cell : cells) {
      const double X = cell.x - mx, Y = cell.y - my;
      numerator_a += cell.weight * (X * (cell.dx - tx) + Y * (cell.dy - ty));
      numerator_b += cell.weight * (X * (cell.dy - ty) - Y * (cell.dx - tx));
      denominator += cell.weight * (X * X + Y * Y);
    }
    const double a = denominator > 0 ? numerator_a / denominator : 0, b = denominator > 0 ? numerator_b / denominator : 0;
    model = {float(a), float(b), float(tx), float(ty), float(mx), float(my)};
    for (auto& cell : cells) {
      const double X = cell.x - mx, Y = cell.y - my;
      const double ex = cell.dx - (a * X - b * Y + tx), ey = cell.dy - (b * X + a * Y + ty);
      const double residual = std::sqrt(ex * ex + ey * ey);
      cell.weight = float(residual <= 1 ? 1 : 1 / residual);
    }
  }
  return model;
}
} // namespace
OpticalFlowGrid build_optical_flow_grid(const OpticalFlowLuma& from, const OpticalFlowLuma& to,
    const std::vector<float>& forward, const std::vector<float>& backward, double gap) {
  const auto width = to.width, height = to.height;
  const auto cells = std::size_t(width) * height;
  if (from.width != width || from.height != height || forward.size() != cells * 2 || backward.size() != cells * 2 || cells == 0)
    throw std::invalid_argument("Optical flow pair differs in size");
  OpticalFlowGrid grid;
  grid.width = width; grid.height = height;
  grid.motion.resize(cells * 2); grid.confidence.resize(cells);
  const float scale = float(1 / std::max(gap, 1.));
  double uncompensated{}, compensated{};
  for (std::uint32_t y = 0; y < height; ++y)
    for (std::uint32_t x = 0; x < width; ++x) {
      const auto i = std::size_t(y) * width + x;
      const float bx = backward[i * 2], by = backward[i * 2 + 1];
      const float qx = float(x) + bx, qy = float(y) + by;
      // The content at p came from q on the previous frame.
      grid.motion[i * 2] = -bx * scale; grid.motion[i * 2 + 1] = -by * scale;
      const float current = float(to.bytes[i]);
      uncompensated += std::abs(current - float(from.bytes[i]));
      compensated += std::abs(current - luma_at(from, qx, qy));
      if (qx < 0 || qy < 0 || qx > float(width - 1) || qy > float(height - 1)) continue;
      const auto f = sample(forward, width, height, qx, qy);
      const float ex = bx + f[0], ey = by + f[1];
      const float tolerance = .01F * (bx * bx + by * by + f[0] * f[0] + f[1] * f[1]) + .5F;
      grid.confidence[i] = std::uint8_t(std::lround(255 * std::exp(-(ex * ex + ey * ey) / tolerance)));
    }
  uncompensated /= 255. * double(cells); compensated /= 255. * double(cells);
  // The retime rule at the default 50% threshold: large change that motion does not explain.
  if (uncompensated > .04 && compensated > .5 * uncompensated) {
    grid.cut = true;
    std::ranges::fill(grid.motion, 0.F); std::ranges::fill(grid.confidence, std::uint8_t{});
    grid.similarity = {0, 0, 0, 0, float(width) * .5F, float(height) * .5F};
    return grid;
  }
  fit_optical_flow_camera(width, height, grid.motion, grid.confidence, grid.translation, grid.similarity);
  return grid;
}
void fit_optical_flow_camera(std::uint32_t width, std::uint32_t height, const std::vector<float>& motion,
    const std::vector<std::uint8_t>& confidence, std::array<float, 2>& translation, std::array<float, 6>& similarity) {
  std::vector<float> xs, ys;
  for (std::size_t i = 0; i < confidence.size(); i += 3)
    if (confidence[i] >= 128) { xs.push_back(motion[i * 2]); ys.push_back(motion[i * 2 + 1]); }
  translation = {median(xs), median(ys)};
  similarity = fit_similarity(width, height, motion, confidence, translation);
}
} // namespace vecto::core
