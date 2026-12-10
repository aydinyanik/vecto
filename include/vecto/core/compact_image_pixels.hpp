#pragma once
#include "vecto/core/image_intent.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace vecto::core {
// The decoded pixels of a render pass without alpha, held at the pass's channel count: gray (1),
// x/y (2) or rgb (3) half floats per pixel instead of half RGBA. They stand as an ImagePixels'
// `external` (with an empty half_rgba) and read as the opaque RGBA the pass displays:
// (v, v, v, 1), (x, y, 0, 1) and (r, g, b, 1). Linear input only: these values are exact.
class CompactImagePixels final : public ExternalImage {
 public:
  // `layout` gives the image's size, windows and labels; its pixel storage is not kept.
  CompactImagePixels(const ImagePixels& layout, std::uint8_t channels, std::vector<std::uint16_t> samples);
  std::size_t byte_size() const noexcept override { return samples_.size() * sizeof(std::uint16_t); }
  bool device_memory() const noexcept override { return false; }
  // A new half-RGBA copy of the pixels, for consumers that read RGBA.
  std::shared_ptr<const ImagePixels> cpu_pixels() const override;
  std::uint8_t channels() const noexcept { return channels_; }
  std::size_t pixel_count() const noexcept { return samples_.size() / channels_; }
  HalfPixel pixel(std::size_t index) const noexcept;
  // Writes the RGBA of `count` pixels from pixel `first` on.
  void expand(std::size_t first, std::size_t count, HalfPixel* out) const noexcept;

 private:
  ImagePixels layout_;
  std::uint8_t channels_;
  std::vector<std::uint16_t> samples_;
};

[[nodiscard]] const CompactImagePixels* compact_pixels(const ImagePixels&) noexcept;
// Whether every pixel is readable on the CPU: decoded half RGBA, or compact pixels.
[[nodiscard]] bool has_cpu_pixels(const ImagePixels&) noexcept;
// Half-RGBA pixels: the image itself, or an expanded copy (with the same preview) of compact pixels.
[[nodiscard]] std::shared_ptr<const ImagePixels> rgba_pixels(std::shared_ptr<const ImagePixels>);
}  // namespace vecto::core
