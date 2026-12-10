#pragma once
#include <bit>
#include <cmath>
#include <cstdint>
#include <span>

namespace vecto::core {
inline double decode_sound_pcm(std::span<const std::uint8_t> bytes, std::size_t at,
                               std::uint32_t bits, std::uint32_t format) noexcept {
  const auto size = bits / 8;
  if (!size || size > 4 || at > bytes.size() || size > bytes.size() - at) return 0.0;
  std::uint32_t value{};
  for (std::size_t i = 0; i < size; ++i) value |= std::uint32_t(bytes[at + i]) << (8 * i);
  if (format == 3 && bits == 32) return std::bit_cast<float>(value);
  if (bits == 8) return (double(value) - 128.0) / 128.0;
  const double sign = std::ldexp(1.0, int(bits) - 1);
  return (value >= sign ? double(value) - 2.0 * sign : double(value)) / sign;
}
} // namespace vecto::core
