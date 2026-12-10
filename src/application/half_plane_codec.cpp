#include "half_plane_codec.hpp"
#include "vecto/core/page_backed_memory.hpp"
#include <zstd.h>
#include <cstdint>

namespace vecto::core {
// Lossless: every F16 bit survives, including negative/HDR values and alpha.
// Low and high bytes of each half split into two planes, each delta coded,
// so zstd sees the smooth exponent bytes apart from the noisy mantissa bytes.
std::vector<std::byte> encode_half_planes(std::span<const std::byte> input) {
  const auto half = input.size() / 2;
  // Frame-sized scratch is page-backed like the frames (see page_backed_memory.hpp).
  auto planes = page_backed_bytes(input.size());
  std::uint8_t previous_low{}, previous_high{};
  for (std::size_t i = 0; i < half; ++i) {
    const auto low = std::to_integer<std::uint8_t>(input[i * 2]), high = std::to_integer<std::uint8_t>(input[i * 2 + 1]);
    planes[i] = std::byte(std::uint8_t(low - previous_low));
    planes[half + i] = std::byte(std::uint8_t(high - previous_high));
    previous_low = low; previous_high = high;
  }
  if (input.size() % 2) planes.back() = input.back();
  auto result = page_backed_bytes(ZSTD_compressBound(planes.size()));
  // Level 1: frames are written while idle on worker threads and read back
  // ahead of playback; decode speed matters more than the last few percent.
  const auto size = ZSTD_compress(result.data(), result.size(), planes.data(), planes.size(), 1);
  if (ZSTD_isError(size)) return {};
  result.resize(size);
  return result;
}
bool decode_half_planes(std::span<const std::byte> input, std::span<std::byte> output) {
  auto planes = page_backed_bytes(output.size());
  const auto size = ZSTD_decompress(planes.data(), planes.size(), input.data(), input.size());
  if (ZSTD_isError(size) || size != output.size()) return false;
  const auto half = output.size() / 2;
  std::uint8_t low{}, high{};
  for (std::size_t i = 0; i < half; ++i) {
    low = std::uint8_t(low + std::to_integer<std::uint8_t>(planes[i]));
    high = std::uint8_t(high + std::to_integer<std::uint8_t>(planes[half + i]));
    output[i * 2] = std::byte(low); output[i * 2 + 1] = std::byte(high);
  }
  if (output.size() % 2) output.back() = planes.back();
  return true;
}
} // namespace vecto::core
