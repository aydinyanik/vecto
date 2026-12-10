#pragma once
#include <cstdint>

namespace vecto::core {
struct SystemMemory {
  std::uint64_t total, available;
  std::uint64_t free{};         // Truly free: `available` also counts disk cache.
  bool reclaim_signal{};        // The system says when it takes memory from programs (MemoryWatcher).
};
// Installed and currently available physical memory; 2 GiB / 1 GiB when the system cannot tell.
[[nodiscard]] SystemMemory system_memory();
// What a holder keeps available: 1 GiB where the system signals reclaim, since the holder can answer the
// moment it starts; otherwise the larger of 2 GiB or 1/32 of RAM.
[[nodiscard]] std::uint64_t automatic_memory_margin(const SystemMemory& memory);
// Twice that for source frames a file can give back, so they give way to cached timeline frames, which
// cost far more to make again.
[[nodiscard]] std::uint64_t automatic_source_memory_margin(const SystemMemory& memory);
// Auto memory, the one rule for every in-memory cache of data that can be made again: use as much
// as is safe. A cache that holds `held` bytes may keep everything except a reserve for the system
// and other applications (the larger of 4 GiB or an eighth of RAM), and never more than it holds
// plus what is available minus its margin. Read it again as memory changes (MemoryWatcher::latest),
// so another application's growth shrinks the cache.
[[nodiscard]] std::uint64_t automatic_memory_limit(std::uint64_t held, const SystemMemory& memory);
[[nodiscard]] std::uint64_t automatic_source_memory_limit(std::uint64_t held, const SystemMemory& memory);
} // namespace vecto::core
