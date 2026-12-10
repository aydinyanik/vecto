#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace vecto::application {
// Disposable output resources, not document intent. Final CPU staging is streamed.
inline constexpr std::uint32_t maximum_output_axis = 16384;
// 8192 x 8192: the largest Material Output Size renders square (procedural-materials.md MAT-013).
inline constexpr std::uint64_t maximum_output_pixels = 64ULL * 1024 * 1024;
inline constexpr std::size_t maximum_output_strip_bytes = 4ULL * 1024 * 1024;
[[nodiscard]] constexpr std::uint32_t output_strip_rows(std::uint32_t width) noexcept {
  return width ? static_cast<std::uint32_t>(std::max<std::size_t>(1,
      std::min<std::size_t>(256,maximum_output_strip_bytes/(std::size_t(width)*16)))) : 0;
}
} // namespace vecto::application
