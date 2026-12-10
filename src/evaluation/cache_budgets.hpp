#pragma once

#include <cstddef>

namespace vecto::core {
// Bounds for the evaluator's content-keyed caches. Entry caps keep lookups and
// eviction scans small; byte budgets bound memory when entries are large.
inline constexpr std::size_t kCacheEntriesPerOwner = 32;
inline constexpr std::size_t kPathCacheEntries = 65536;
inline constexpr std::size_t kPathCacheBytes = 256U * 1024U * 1024U;
inline constexpr std::size_t kBendCacheEntries = 4096;
inline constexpr std::size_t kBendCacheBytes = 256U * 1024U * 1024U;
inline constexpr std::size_t kBooleanCacheEntries = 4096;
inline constexpr std::size_t kBooleanCacheBytes = 128U * 1024U * 1024U;
inline constexpr std::size_t kGenerateCacheEntries = 4096;
inline constexpr std::size_t kGenerateCacheBytes = 256U * 1024U * 1024U;
}  // namespace vecto::core
