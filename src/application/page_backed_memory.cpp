#include "vecto/core/page_backed_memory.hpp"
#include <cstdint>
#if defined(__GLIBC__)
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace vecto::core {
std::size_t page_backed_capacity(std::size_t bytes) noexcept {
#if defined(__GLIBC__) && SIZE_MAX > UINT32_MAX
  // DEFAULT_MMAP_THRESHOLD_MAX: requests of at least this size are always mapped, and freeing them
  // leaves the dynamic threshold unchanged.
  constexpr std::size_t always_mapped = std::size_t{32} << 20;
  if (bytes >= kPageBackedBytes && bytes < always_mapped) return always_mapped;
#endif
  return bytes;
}
void keep_padding_small([[maybe_unused]] const void* data, [[maybe_unused]] std::size_t used,
    [[maybe_unused]] std::size_t capacity) noexcept {
#if defined(__GLIBC__)
  const auto page = std::uintptr_t(sysconf(_SC_PAGESIZE));
  const auto base = reinterpret_cast<std::uintptr_t>(data);
  const auto begin = (base + used + page - 1) / page * page;
  const auto end = (base + capacity) / page * page;
  if (end > begin) (void)madvise(reinterpret_cast<void*>(begin), end - begin, MADV_NOHUGEPAGE);
#endif
}
std::vector<std::byte> page_backed_bytes(std::size_t size) {
  const auto capacity = page_backed_capacity(size);
  std::vector<std::byte> storage;
  storage.reserve(capacity);
  if (capacity > size) keep_padding_small(storage.data(), size, capacity);
  storage.resize(size);
  return storage;
}
} // namespace vecto::core
