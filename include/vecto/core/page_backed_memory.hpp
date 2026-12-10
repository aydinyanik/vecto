#pragma once
// Large buffers that a cache fill allocates and releases in bursts from many threads (decoded video
// frames, RAM-tier copies of rendered frames). glibc raises its mmap threshold to the size of every
// mapped block it frees, up to 32 MiB on 64-bit, after which such buffers come from malloc arenas and
// stay resident when freed (a heap top pinned by small live objects is never trimmed). Requests of at
// least that upper threshold are always mapped and never move it, so these buffers reserve it: each is
// mapped on its own and returned to the system when released. Untouched padding costs address space,
// not memory: it inflates committed memory (Committed_AS) by up to 8x for 4 MiB buffers (1.1x for a
// 1440x2560 half-float frame), which matters only under strict overcommit (vm.overcommit_memory=2).
// Each buffer is one or two mappings; vm.max_map_count (1048576 with systemd >= 256, else 65530)
// bounds them. Other platforms keep the plain size (their large blocks already bypass the heap).
#include <cstddef>
#include <vector>

namespace vecto::core {
// Buffers smaller than this keep the ordinary allocation.
inline constexpr std::size_t kPageBackedBytes = std::size_t{4} << 20;
// Bytes to reserve for a buffer of `bytes`: 32 MiB for buffers of 4 MiB up to 32 MiB on 64-bit glibc,
// otherwise `bytes`.
[[nodiscard]] std::size_t page_backed_capacity(std::size_t bytes) noexcept;
// With transparent huge pages set to "always", a fault in a 2 MiB region that lies wholly inside the
// mapping takes a whole huge page: keeps huge pages out of the untouched padding [used, capacity) of a
// buffer reserved with page_backed_capacity().
void keep_padding_small(const void* data, std::size_t used, std::size_t capacity) noexcept;
// `size` bytes (value-initialized) reserved with page_backed_capacity(), padding kept small.
[[nodiscard]] std::vector<std::byte> page_backed_bytes(std::size_t size);
} // namespace vecto::core
