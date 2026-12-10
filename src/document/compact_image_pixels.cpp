#include "vecto/core/compact_image_pixels.hpp"

#include <stdexcept>

namespace vecto::core {
namespace {
constexpr std::uint16_t kHalfOne = 0x3C00;
}

CompactImagePixels::CompactImagePixels(const ImagePixels& layout, std::uint8_t channels,
                                       std::vector<std::uint16_t> samples)
    : channels_(channels), samples_(std::move(samples)) {
  if (channels < 1 || channels > 3 || samples_.size() != std::size_t(layout.width) * layout.height * channels)
    throw std::invalid_argument("Compact pixels need one to three channels for every pixel");
  layout_.width = layout.width; layout_.height = layout.height;
  layout_.source_width = layout.source_width; layout_.source_height = layout.source_height;
  layout_.orientation = layout.orientation;
  layout_.data_x = layout.data_x; layout_.data_y = layout.data_y;
  layout_.full_x = layout.full_x; layout_.full_y = layout.full_y;
  layout_.full_width = layout.full_width; layout_.full_height = layout.full_height;
  layout_.status = layout.status; layout_.interpretation = layout.interpretation;
  layout_.pixel_aspect_num = layout.pixel_aspect_num; layout_.pixel_aspect_den = layout.pixel_aspect_den;
}

HalfPixel CompactImagePixels::pixel(std::size_t index) const noexcept {
  const auto* sample = samples_.data() + index * channels_;
  switch (channels_) {
    case 1: return {sample[0], sample[0], sample[0], kHalfOne};
    case 2: return {sample[0], sample[1], 0, kHalfOne};
    default: return {sample[0], sample[1], sample[2], kHalfOne};
  }
}

void CompactImagePixels::expand(std::size_t first, std::size_t count, HalfPixel* out) const noexcept {
  for (std::size_t i = 0; i < count; ++i) out[i] = pixel(first + i);
}

std::shared_ptr<const ImagePixels> CompactImagePixels::cpu_pixels() const {
  auto pixels = std::make_shared<ImagePixels>(layout_);
  pixels->half_rgba.resize(pixel_count());
  expand(0, pixels->half_rgba.size(), pixels->half_rgba.data());
  return pixels;
}

const CompactImagePixels* compact_pixels(const ImagePixels& pixels) noexcept {
  return pixels.half_rgba.empty() ? dynamic_cast<const CompactImagePixels*>(pixels.external.get()) : nullptr;
}

bool has_cpu_pixels(const ImagePixels& pixels) noexcept {
  const auto count = std::size_t(pixels.width) * pixels.height;
  if (!count) return false;
  if (pixels.half_rgba.size() == count) return true;
  const auto* compact = compact_pixels(pixels);
  return compact && compact->pixel_count() == count;
}

std::shared_ptr<const ImagePixels> rgba_pixels(std::shared_ptr<const ImagePixels> pixels) {
  const auto* compact = pixels ? compact_pixels(*pixels) : nullptr;
  if (!compact) return pixels;
  auto expanded = std::make_shared<ImagePixels>(*pixels);
  expanded->external.reset();
  expanded->half_rgba.resize(compact->pixel_count());
  compact->expand(0, expanded->half_rgba.size(), expanded->half_rgba.data());
  return expanded;
}
}  // namespace vecto::core
