#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace vecto::core::image_limits {
// Disposable resource policy, not authored document properties. Per-file and
// per-decode limits: an uncompressed float source plus headers, and tiled decode
// staging plus rows for an 8192-square RGBA image (1 GiB as working float pixels).
inline constexpr std::size_t source_bytes = 1152ULL * 1024 * 1024;
// Larger still sources are read from their file when decoded instead of kept in memory (no size limit).
inline constexpr std::size_t resident_source_bytes = 256ULL * 1024 * 1024;
inline constexpr std::size_t working_bytes = 2304ULL * 1024 * 1024;
inline constexpr std::uint32_t dimension = 16384;
// OIIO's process-wide header check: the uncompressed size the dimension and four-channel limits
// allow at 8-byte samples. Each decode checks its own need against its Limits before allocating.
inline constexpr int native_header_mib = int(std::uint64_t(dimension) * dimension * 4 * 8 >> 20);
// Memory every placed image shares, sized from installed RAM (src/application/system_memory.cpp):
// decoded pixels held for display, half of RAM and at least 2048 MiB (a render's passes at
// 4K take 66 MiB each), and image source files kept by the document and its undo history,
// a quarter of RAM and at least 2304 MiB.
[[nodiscard]] std::size_t decoded_budget();
[[nodiscard]] std::size_t retained_source_budget();
// "2048 MiB", or whole GiB from 10 GiB, for limit messages.
[[nodiscard]] std::string budget_text(std::size_t bytes);
} // namespace vecto::core::image_limits
