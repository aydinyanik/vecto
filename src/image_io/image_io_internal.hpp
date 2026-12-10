#pragma once
#include "vecto/image_io/image_io.hpp"
#include "vecto/core/half_float.hpp"
#include <cmath>
#include <limits>
#include <stdexcept>

namespace vecto::image_io::detail {
// Fixed once at process startup, never changed around concurrent jobs. The
// dedicated output verifier may select 512 MiB for trusted streamed-file headers;
// editor/import processes use the shared image budget. Mixing roles fails explicitly.
void initialize_codec_runtime(int native_header_mib = core::image_limits::native_header_mib);
inline void cancelled(std::stop_token stop) {
  if (stop.stop_requested()) throw std::runtime_error("Image operation cancelled");
}
inline std::size_t pixel_count(std::uint32_t width, std::uint32_t height,
                               Limits limits) {
  if (!width || !height || width > limits.dimension || height > limits.dimension ||
      width > static_cast<std::uint32_t>(std::numeric_limits<int>::max()) ||
      height > static_cast<std::uint32_t>(std::numeric_limits<int>::max()))
    throw std::runtime_error("Image dimensions exceed the configured limit");
  const auto count = static_cast<std::uint64_t>(width) * height;
  // Two image buffers plus scanline conversion staging. This bounds adapter
  // allocations; upstream codec scratch still needs the packet's process gate.
  if (count > std::numeric_limits<std::size_t>::max() / (2 * sizeof(color::Pixel)) ||
      count * (2 * sizeof(color::Pixel)) + std::uint64_t(width) * (3 * sizeof(color::Pixel)) > limits.working_bytes)
    throw std::runtime_error("Image exceeds the configured working-memory limit");
  return static_cast<std::size_t>(count);
}
// Pixels of one decode within limits: its output (8 bytes a pixel as half RGBA, kept as decoded;
// float output counts twice, for the copy callers convert it into) plus `staging` bytes.
inline std::size_t decode_pixel_count(std::uint32_t width, std::uint32_t height, Limits limits, bool half,
                                      std::uint64_t staging) {
  if (!width || !height || width > limits.dimension || height > limits.dimension ||
      width > static_cast<std::uint32_t>(std::numeric_limits<int>::max()) ||
      height > static_cast<std::uint32_t>(std::numeric_limits<int>::max()))
    throw std::runtime_error("Image dimensions exceed the configured limit");
  const auto count = static_cast<std::uint64_t>(width) * height;
  const std::uint64_t pixel = half ? 4 * sizeof(std::uint16_t) : 2 * sizeof(color::Pixel);
  if (count > std::numeric_limits<std::uint64_t>::max() / pixel || staging > limits.working_bytes ||
      count * pixel > limits.working_bytes - staging)
    throw std::runtime_error("Image exceeds the configured working-memory limit");
  return static_cast<std::size_t>(count);
}
inline constexpr std::uint16_t half_nan = core::kHalfNaN;
// A NaN or Inf sample marks its whole pixel: every channel becomes NaN, so the pixel
// is recognizable after any storage (float, half, compact half) and is repaired as a whole.
inline bool mark_nonfinite(color::Pixel& pixel) noexcept {
  for (float value : pixel) {
    if (!std::isfinite(value)) {
      pixel.fill(std::numeric_limits<float>::quiet_NaN());
      return true;
    }
  }
  return false;
}
// Index of source pixel (x, y) in the oriented output (EXIF orientation 1-8).
inline std::size_t oriented_index(int x, int y, const Metadata& m) {
  const int w = static_cast<int>(m.source_width), h = static_cast<int>(m.source_height);
  int u = x, v = y;
  switch (m.orientation) {
    case 2: u = w-1-x; break;
    case 3: u = w-1-x; v = h-1-y; break;
    case 4: v = h-1-y; break;
    case 5: u = y; v = x; break;
    case 6: u = h-1-y; v = x; break;
    case 7: u = h-1-y; v = w-1-x; break;
    case 8: u = y; v = w-1-x; break;
    default: break;
  }
  return static_cast<std::size_t>(v) * m.width + u;
}
}  // namespace vecto::image_io::detail
