#pragma once
// Large transfer buffers of the Ganesh Vulkan contexts: the staging buffer of every texture upload and the
// transfer buffer of every asynchronous readback (the playback cache's RAM-tier copies). Ganesh creates
// readback buffers for one use each and frees staging buffers whenever its resource budget is full, so a
// cache fill allocated and freed several frame-sized blocks of driver memory per frame on the UI thread.
//
// The process keeps one pool of such memory for every context. Its blocks are plain allocations of the
// memory type Skia's allocator would pick (never dedicated to one buffer, so any later buffer may bind
// them: VUID-vkBindBufferMemory-memory-01508), persistently mapped, and handed to the next transfer
// buffer of the same device and memory type that fits. Freed blocks are kept within one process-wide
// bound, charged while kept to the playback cache ledger of their heap (GPU for device-local memory,
// else RAM: host-visible upload memory of a discrete GPU), and freed after
// kTransferReuseAge without use by the pool's own timer, also when every context is idle.
#include "include/gpu/vk/VulkanMemoryAllocator.h"
#include <vulkan/vulkan.h>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

namespace vecto::renderer::linux_platform {
// From 1 MiB up. Playback from the RAM tier writes a tiled effect (Noise: one 512 px F16 tile, 2 MiB,
// per write) with one staging buffer per tile. Below the former 4 MiB threshold these went to Skia's
// allocator, which took a new 4 MiB host block from the driver for each and freed it after the frame:
// 28 allocations per played frame at 4K, two thirds of the UI thread's time.
inline constexpr VkDeviceSize kTransferReuseBytes = VkDeviceSize{1} << 20;
// At most this many blocks and bytes kept by the whole process, each for at most kTransferReuseAge.
// 4K playback from the RAM tier writes its 80 MB rasters in 16 MiB bands (SkiaPlaybackCache::upload),
// up to 12 of them in flight; with room for fewer, the rest were freed and reallocated inside the
// presentation flush (5-30 ms each). The idle fill between plays keeps four ~80 MiB readback blocks
// beside them; with a 384 MiB bound those evicted the upload blocks before the next play. The age
// covers seconds of GPU-cached frames in between. The count holds the tile staging of the two or three
// frames in flight (about 30 tiles a frame at 4K); the byte bound still limits large blocks.
inline constexpr std::size_t kTransferReuseCount = 128;
inline constexpr VkDeviceSize kTransferReuseLimit = VkDeviceSize{512} << 20;
inline constexpr std::chrono::milliseconds kTransferReuseAge{10000};
// Upload blocks created ahead on the pool thread, within the bounds above, whenever an upload buffer
// needs a new one.
inline constexpr int kTransferSpares = 4;

[[nodiscard]] constexpr bool transfer_usage(skgpu::VulkanMemoryAllocator::BufferUsage usage) noexcept {
  return usage == skgpu::VulkanMemoryAllocator::BufferUsage::kTransfersFromCpuToGpu ||
      usage == skgpu::VulkanMemoryAllocator::BufferUsage::kTransfersFromGpuToCpu;
}
// Whether upload blocks prefer host-cached memory, as readback blocks do. Windows: vkAllocateMemory of the
// first host-coherent type (not cached; NVIDIA lists it first) took 28 ms per MiB whenever the driver had
// none of it recycled: 447 ms for each 16 MiB upload band, 38 ms for a 1.5 MiB tile. A playback-cache
// answer from a RAM copy takes one block per band on the UI thread, so a 97 MiB effect raster stalled a
// frame for 2.8-3.6 s. A cached block of the same size allocates in under 2 ms and is written as fast.
// Other platforms keep Skia's choice: block creation there was measured at 11-48 ms, the cached type not.
#if defined(_WIN32)
inline constexpr bool kTransferUploadsPreferCached = true;
#else
inline constexpr bool kTransferUploadsPreferCached = false;
#endif
// The memory type Skia's VMA allocator chooses for a transfer buffer (VulkanAMDMemoryAllocator: uploads
// require host-visible coherent memory, readbacks host-visible memory and prefer cached; VMA takes the
// lowest index of the lowest cost and avoids AMD device-coherent types), except that uploads prefer
// cached memory too where kTransferUploadsPreferCached says so. Empty when none qualifies.
[[nodiscard]] std::optional<std::uint32_t> transfer_memory_type(const VkPhysicalDeviceMemoryProperties& memory,
    std::uint32_t allowed_types, skgpu::VulkanMemoryAllocator::BufferUsage usage) noexcept;

// What the pool needs of a device. The keeper holds the device alive while blocks of it exist.
struct TransferDevice final {
  VkDevice device{};
  VkPhysicalDeviceMemoryProperties memory{};
  VkDeviceSize atom{1};  // nonCoherentAtomSize
  std::shared_ptr<void> keeper;
};

struct TransferPoolUsage final {
  std::size_t kept{}, used{};
  VkDeviceSize kept_bytes{}, used_bytes{};
  std::uint64_t created{}, reused{}, released{}, uncharged{};
};

class TransferMemoryPool final {
 public:
  using Usage = skgpu::VulkanMemoryAllocator::BufferUsage;
  // The process pool (never destroyed; its timer stops at exit).
  [[nodiscard]] static TransferMemoryPool& shared();
  // Memory for a transfer `buffer` of at least kTransferReuseBytes: a kept block that fits, else a new
  // block (for an upload, also kTransferSpares more like it, created ahead on the pool thread). Empty (the caller allocates elsewhere) for other buffers, protected memory or when the
  // driver refuses. Thread-safe.
  [[nodiscard]] std::optional<VkResult> allocate(const std::shared_ptr<const TransferDevice>& device, VkBuffer buffer,
      Usage usage, std::uint32_t flags, skgpu::VulkanBackendMemory* memory);
  // Whether `memory` is a block of this pool. The calls below take only such handles.
  [[nodiscard]] bool owns(const skgpu::VulkanBackendMemory& memory) const;
  // Keeps a freed block within the bounds (and charged), frees it otherwise.
  void free(const skgpu::VulkanBackendMemory& memory);
  void info(const skgpu::VulkanBackendMemory& memory, skgpu::VulkanAlloc* allocation) const;
  [[nodiscard]] void* map(const skgpu::VulkanBackendMemory& memory) const;
  [[nodiscard]] VkResult flush(const skgpu::VulkanBackendMemory& memory, VkDeviceSize offset, VkDeviceSize size) const;
  [[nodiscard]] VkResult invalidate(const skgpu::VulkanBackendMemory& memory, VkDeviceSize offset, VkDeviceSize size) const;
  [[nodiscard]] TransferPoolUsage usage() const;
  // Playback starts: tops the kept upload blocks of the last created kind up to kTransferSpares, created
  // on the pool thread. Kept blocks expire during a pause while Ganesh still caches its own staging, so
  // the first frames find staging and the demand peak seconds later allocated inside a frame (27-48 ms).
  void prepare_uploads();
  // Frees every kept block now and drops pending spares (tests; the timer frees after kTransferReuseAge).
  void release_kept();
  // Call on the application thread before Vulkan loader/layer static teardown.
  // Stops reuse; outstanding blocks are freed directly when their owners release.
  void shutdown();

 private:
  struct Impl;
  TransferMemoryPool();
  ~TransferMemoryPool();
  std::unique_ptr<Impl> impl_;
};
}  // namespace vecto::renderer::linux_platform
