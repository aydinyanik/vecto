#include "content_fill_heal.hpp"
#include "vecto/core/paint_heal.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <map>
#include <stdexcept>
#include <vector>

namespace vecto::core {
namespace {

[[nodiscard]] int floor_tile(int pixel) noexcept {
  return pixel >= 0 ? pixel / kPaintTileSize : -((-pixel + kPaintTileSize - 1) / kPaintTileSize);
}

[[nodiscard]] PaintHealOptions heal_options(const ContentFillOptions& options) noexcept {
  PaintHealOptions heal;
  heal.patch_size = options.patch_size;
  heal.coherence = options.structure;
  heal.adapts_tone = options.color != ContentFillColor::none;
  heal.diffusion = options.color == ContentFillColor::high ? kPaintHealDiffusionMaximum : 5;
  // A fill also makes pixels where there were none, such as an extended canvas.
  heal.keeps_shape = false;
  return heal;
}

}  // namespace

ContentFillImage content_fill_by_healing(const ContentFillImage& source, const PixelMask& hole,
                                         const ContentFillOptions& options, std::stop_token stop) {
  const auto rect = source.rect;
  if (rect.empty() || source.pixels.size() != std::size_t(rect.width) * std::size_t(rect.height))
    throw std::runtime_error("Content-Aware Fill has no pixels to work on");

  // The selection as tiles of coverage, inside the work area.
  const auto bounds = hole.bounds();
  const int x0 = std::max(bounds.x, rect.x), x1 = std::min(bounds.x + bounds.width, rect.x + rect.width);
  const int y0 = std::max(bounds.y, rect.y), y1 = std::min(bounds.y + bounds.height, rect.y + rect.height);
  std::map<PaintTileKey, std::vector<float>> masks;
  std::map<PaintTileKey, std::array<int, 4>> touched;
  for (int y = y0; y < y1; ++y) {
    for (int x = x0; x < x1; ++x) {
      const auto coverage = hole.at(x, y);
      if (coverage == 0) continue;
      const PaintTileKey key{floor_tile(x), floor_tile(y)};
      auto& mask = masks[key];
      if (mask.empty()) mask.assign(kPaintTilePixels, 0.F);
      const int lx = x - key.x * kPaintTileSize, ly = y - key.y * kPaintTileSize;
      mask[std::size_t(ly) * kPaintTileSize + std::size_t(lx)] = float(coverage) / 255.F;
      const auto [entry, added] = touched.try_emplace(key, std::array<int, 4>{lx, ly, lx, ly});
      if (!added) {
        auto& area = entry->second;
        area = {std::min(area[0], lx), std::min(area[1], ly), std::max(area[2], lx), std::max(area[3], ly)};
      }
    }
  }
  if (masks.empty()) return source;

  PaintHealSolver solver(heal_options(options), [&](std::int64_t first, std::int64_t y, std::int64_t count, float* rgba) {
    for (std::int64_t i = 0; i < count; ++i, rgba += 4) {
      const auto x = first + i;
      const bool inside = x >= rect.x && y >= rect.y && x < std::int64_t(rect.x) + rect.width && y < std::int64_t(rect.y) + rect.height;
      if (!inside) {
        std::fill_n(rgba, 4, 0.F);
        continue;
      }
      const auto& pixel = source.pixels[std::size_t(y - rect.y) * std::size_t(rect.width) + std::size_t(x - rect.x)];
      std::copy_n(pixel.begin(), 4, rgba);
    }
  });
  std::vector<PaintHealCoverage> coverage;
  coverage.reserve(masks.size());
  for (const auto& [key, mask] : masks) coverage.push_back({key, mask.data(), touched.at(key)});
  solver.update(coverage);

  std::atomic<bool> cancel{};
  const std::stop_callback canceled(stop, [&cancel] { cancel.store(true, std::memory_order_relaxed); });
  const int scale = solver.solve(0, &cancel);
  if (stop.stop_requested()) throw std::runtime_error("Content-Aware Fill canceled");
  if (scale < 0) throw std::runtime_error("Content-Aware Fill needs more unselected pixels around the selection");

  auto filled = source;
  for (const auto& [key, mask] : masks) {
    const float* healed = solver.healed_tile(key);
    if (!healed) continue;
    const auto& area = touched.at(key);
    for (int ly = area[1]; ly <= area[3]; ++ly) {
      for (int lx = area[0]; lx <= area[2]; ++lx) {
        const auto index = std::size_t(ly) * kPaintTileSize + std::size_t(lx);
        if (mask[index] <= 0.F) continue;
        const int x = key.x * kPaintTileSize + lx, y = key.y * kPaintTileSize + ly;
        auto& pixel = filled.pixels[std::size_t(y - rect.y) * std::size_t(rect.width) + std::size_t(x - rect.x)];
        std::copy_n(healed + index * 4, 4, pixel.begin());
      }
    }
  }
  return filled;
}

}  // namespace vecto::core
