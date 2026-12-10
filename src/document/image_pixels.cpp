#include "vecto/core/image_intent.hpp"
#include "vecto/core/compact_image_pixels.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
std::vector<HalfPixel> half_pixels(std::span<const std::array<float, 4>> pixels) {
  std::vector<HalfPixel> result(pixels.size());
  std::ranges::transform(pixels, result.begin(), float_to_half_pixel);
  return result;
}

std::vector<std::array<float, 4>> float_pixels(const ImagePixels& pixels) {
  if (const auto* compact = compact_pixels(pixels)) {
    std::vector<std::array<float, 4>> result(compact->pixel_count());
    for (std::size_t i = 0; i < result.size(); ++i) result[i] = half_to_float_pixel(compact->pixel(i));
    return result;
  }
  std::vector<std::array<float, 4>> result(pixels.half_rgba.size());
  std::ranges::transform(pixels.half_rgba, result.begin(), half_to_float_pixel);
  return result;
}

void attach_image_preview(ImagePixels& pixels) {
  const auto width = pixels.width, height = pixels.height;
  if (std::max(width, height) <= kImagePreviewEdge || !has_cpu_pixels(pixels)) return;
  const auto* compact = compact_pixels(pixels);
  std::vector<HalfPixel> expanded(compact ? width : 0);  // One source row of compact pixels.
  const double scale = double(kImagePreviewEdge) / std::max(width, height);
  const auto preview_width = std::max<std::uint32_t>(1, std::uint32_t(width * scale + .5));
  const auto preview_height = std::max<std::uint32_t>(1, std::uint32_t(height * scale + .5));
  // Box filter in premultiplied linear light: each preview pixel averages the
  // source pixels whose centers fall in its proportional footprint. Defective (NaN)
  // pixels are left out of the average; a footprint of only defects stays NaN.
  const auto span = [](std::uint32_t index, std::uint32_t count, std::uint32_t source) {
    const auto first = std::uint32_t(std::uint64_t(index) * source / count);
    const auto last = std::uint32_t(std::uint64_t(index + 1) * source / count);
    return std::pair{first, std::max(last, first + 1)};
  };
  auto preview = std::make_shared<ImagePixels>();
  preview->width = preview->source_width = preview->full_width = preview_width;
  preview->height = preview->source_height = preview->full_height = preview_height;
  preview->half_rgba.resize(std::size_t(preview_width) * preview_height);
  std::vector<std::array<float, 4>> row(preview_width);
  std::vector<std::uint32_t> defects(preview_width);
  for (std::uint32_t y = 0; y < preview_height; ++y) {
    std::ranges::fill(row, std::array<float, 4>{});
    std::ranges::fill(defects, 0U);
    const auto [top, bottom] = span(y, preview_height, height);
    for (auto sy = top; sy < bottom; ++sy) {
      if (compact) compact->expand(std::size_t(sy) * width, width, expanded.data());
      const auto* source = compact ? expanded.data() : pixels.half_rgba.data() + std::size_t(sy) * width;
      for (std::uint32_t x = 0; x < preview_width; ++x) {
        const auto [left, right] = span(x, preview_width, width);
        for (auto sx = left; sx < right; ++sx) {
          const auto value = half_to_float_pixel(source[sx]);
          if (pixels.nonfinite_pixels && std::isnan(value[3])) {
            ++defects[x];
            continue;
          }
          for (int c = 0; c < 4; ++c) row[x][std::size_t(c)] += value[std::size_t(c)];
        }
      }
    }
    for (std::uint32_t x = 0; x < preview_width; ++x) {
      const auto [left, right] = span(x, preview_width, width);
      const auto samples = std::size_t(right - left) * (bottom - top);
      auto& stored = preview->half_rgba[std::size_t(y) * preview_width + x];
      if (defects[x] == samples) {
        stored.fill(kHalfNaN);
        ++preview->nonfinite_pixels;
        continue;
      }
      const auto weight = 1.F / float(samples - defects[x]);
      auto value = row[x];
      for (auto& channel : value) channel *= weight;
      stored = float_to_half_pixel(value);
    }
  }
  pixels.preview = std::move(preview);
}
}  // namespace vecto::core
