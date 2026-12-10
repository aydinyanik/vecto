#include "vulkan_transfer_reuse.hpp"
#include "vecto/core/playback_cache.hpp"
#include <algorithm>
#include <bit>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

namespace vecto::renderer::linux_platform {
namespace {
using Clock = std::chrono::steady_clock;
// One allocation of the pool, owned by it; its address is the handle Ganesh holds.
struct Block final {
  std::shared_ptr<const TransferDevice> device;
  VkDeviceMemory memory{};
  VkDeviceSize size{};
  std::uint32_t type{};
  VkMemoryPropertyFlags flags{};
  void* mapped{};
  bool kept{};
  Clock::time_point since;
  std::shared_ptr<void> charge;  // the ledger charge while kept
};
void destroy(std::unique_ptr<Block> block) {
  if (block && block->memory) vkFreeMemory(block->device->device, block->memory, nullptr);  // also unmaps
}
// A new block's size: rounded up to an eighth of its power-of-two class (at most 12.5% more). Transfers
// of a growing raster (cache-fill readbacks of a spreading effect, ~0.3 MB larger every frame at 4K)
// never fit an exact-size kept block, so each allocated a fresh one (11-16 ms) and crowded out the rest.
VkDeviceSize block_size(VkDeviceSize size) {
  const auto step = std::max<VkDeviceSize>(std::bit_floor(size) / 8, 1);
  return (size + step - 1) / step * step;
}
// A new mapped block, or empty when the driver refuses.
std::unique_ptr<Block> create_block(const std::shared_ptr<const TransferDevice>& device, std::uint32_t type, VkDeviceSize size) {
  auto block = std::make_unique<Block>();
  block->device = device;
  block->size = size;
  block->type = type;
  block->flags = device->memory.memoryTypes[type].propertyFlags;
  const VkMemoryAllocateInfo info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, nullptr, size, type};
  if (vkAllocateMemory(device->device, &info, nullptr, &block->memory) != VK_SUCCESS) return {};
  if (vkMapMemory(device->device, block->memory, 0, VK_WHOLE_SIZE, 0, &block->mapped) != VK_SUCCESS) {
    destroy(std::move(block));
    return {};
  }
  return block;
}
// The non-coherent range around [offset, offset + size) of a block, in whole atoms.
VkMappedMemoryRange atom_range(const Block& block, VkDeviceSize offset, VkDeviceSize size) {
  const auto atom = std::max<VkDeviceSize>(1, block.device->atom);
  const auto first = offset / atom * atom;
  const auto end = size == VK_WHOLE_SIZE ? block.size : std::min(block.size, (offset + size + atom - 1) / atom * atom);
  return {VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, nullptr, block.memory, first, end > first ? end - first : 0};
}
}  // namespace

std::optional<std::uint32_t> transfer_memory_type(const VkPhysicalDeviceMemoryProperties& memory,
    std::uint32_t allowed_types, skgpu::VulkanMemoryAllocator::BufferUsage usage) noexcept {
  using Use = skgpu::VulkanMemoryAllocator::BufferUsage;
  const VkMemoryPropertyFlags required = usage == Use::kTransfersFromCpuToGpu
      ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT : VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT;
  const bool cached = usage == Use::kTransfersFromGpuToCpu || kTransferUploadsPreferCached;
  const VkMemoryPropertyFlags preferred = cached ? VK_MEMORY_PROPERTY_HOST_CACHED_BIT : 0;
  constexpr VkMemoryPropertyFlags avoided = 0x40 | 0x80;  // DEVICE_COHERENT_AMD | DEVICE_UNCACHED_AMD
  std::optional<std::uint32_t> best;
  int best_cost{};
  for (std::uint32_t i = 0; i < memory.memoryTypeCount && i < 32; ++i) {
    const auto flags = memory.memoryTypes[i].propertyFlags;
    if (!(allowed_types & (1u << i)) || (flags & required) != required || (flags & VK_MEMORY_PROPERTY_PROTECTED_BIT))
      continue;
    const int cost = std::popcount(preferred & ~flags) + std::popcount(flags & avoided);
    if (!best || cost < best_cost) { best = i; best_cost = cost; }
  }
  return best;
}

struct TransferMemoryPool::Impl final {
  mutable std::mutex mutex;  // everything below
  std::condition_variable timer;
  std::unordered_map<skgpu::VulkanBackendMemory, std::unique_ptr<Block>> blocks;  // every live block
  std::vector<Block*> kept;                                                        // oldest first
  VkDeviceSize kept_bytes{}, used_bytes{};
  std::uint64_t created{}, reused{}, released{}, uncharged{};
  // Blocks to create ahead on the pool thread (see TransferMemoryPool::allocate).
  struct Spare final { std::shared_ptr<const TransferDevice> device; std::uint32_t type{}; VkDeviceSize size{}; };
  std::vector<Spare> spares;
  // The kind of the last upload block created on demand (see prepare_uploads()); weak, so it never keeps a device.
  std::weak_ptr<const TransferDevice> upload_device;
  std::uint32_t upload_type{};
  VkDeviceSize upload_size{};
  bool spare_running{};          // the pool thread is creating one, unlocked
  std::uint64_t spare_epoch{};   // release_kept() drops spares created before it
  std::thread thread;
  bool exiting{};

  static skgpu::VulkanBackendMemory handle(const Block* block) { return reinterpret_cast<skgpu::VulkanBackendMemory>(block); }
  Block* find(const skgpu::VulkanBackendMemory& memory) const {
    const auto found = blocks.find(memory);
    return found == blocks.end() ? nullptr : found->second.get();
  }
  // Removes a kept block from the pool and returns it for freeing outside the lock. Under the mutex.
  std::unique_ptr<Block> take(Block* block) {
    std::erase(kept, block);
    kept_bytes -= block->size;
    ++released;
    auto owned = std::move(blocks.at(handle(block)));
    blocks.erase(handle(block));
    return owned;
  }
  // Creates spares, and frees kept blocks older than kTransferReuseAge, also while every context is idle.
  void run() {
    std::unique_lock lock(mutex);
    while (!exiting) {
      if (!spares.empty()) {
        auto spare = std::move(spares.back());
        spares.pop_back();
        spare_running = true;
        const auto epoch = spare_epoch;
        lock.unlock();
        keep_spare(std::move(spare), epoch);
        lock.lock();
        spare_running = false;
        timer.notify_all();
        continue;
      }
      if (kept.empty()) { timer.wait(lock); continue; }
      const auto now = Clock::now();
      if (const auto due = kept.front()->since + kTransferReuseAge; now < due) { timer.wait_until(lock, due); continue; }
      std::vector<std::unique_ptr<Block>> expired;
      while (!kept.empty() && kept.front()->since + kTransferReuseAge <= now) expired.push_back(take(kept.front()));
      lock.unlock();
      for (auto& block : expired) destroy(std::move(block));
      lock.lock();
    }
  }
  // Creates, charges and keeps a spare, evicting the oldest kept blocks out of the bounds like a freed
  // block does: idle cache-fill readback blocks (4 × 80 MiB at 4K) otherwise left no room for the
  // upload staging that 4K playback from RAM needs. Unlocked.
  void keep_spare(Spare spare, std::uint64_t epoch) {
    auto block = create_block(spare.device, spare.type, spare.size);
    if (!block) return;
    // Fault the pages in here: the first copy into untouched mapped memory took ~10 ms per 16 MiB
    // upload band on the UI thread, against ~1 ms into a block used before.
    std::memset(block->mapped, 0, std::size_t(spare.size));
    if (!(block->flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) {
      const auto range = atom_range(*block, 0, VK_WHOLE_SIZE);
      (void)vkFlushMappedMemoryRanges(block->device->device, 1, &range);
    }
    auto charge = core::PlaybackCache::instance().reserve_if_free(spare.size, block->flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    std::vector<std::unique_ptr<Block>> evicted;
    {
      const std::scoped_lock lock(mutex);
      if (charge && !exiting && epoch == spare_epoch && spare.size <= kTransferReuseLimit) {
        while (!kept.empty() && (kept.size() >= kTransferReuseCount || kept_bytes + spare.size > kTransferReuseLimit))
          evicted.push_back(take(kept.front()));
        block->kept = true;
        block->since = Clock::now();
        block->charge = std::move(charge);
        kept.push_back(block.get());
        kept_bytes += spare.size;
        ++created;
        blocks.emplace(handle(block.get()), std::move(block));
      }
    }
    for (auto& old : evicted) destroy(std::move(old));
    if (!block) return;
    charge.reset();
    destroy(std::move(block));
  }
  // Queues up to `count` spares of one kind within the bounds and wakes the pool thread. Under the mutex.
  void queue_spares(const std::shared_ptr<const TransferDevice>& device, std::uint32_t type, VkDeviceSize size, int count) {
    for (int i = 0; i < count && kept.size() + spares.size() < kTransferReuseCount; ++i) spares.push_back({device, type, size});
    if (!thread.joinable()) thread = std::thread([this] { run(); });
    timer.notify_all();
  }
  void stop() {
    { const std::scoped_lock lock(mutex); exiting = true; }
    timer.notify_all();
    if (thread.joinable()) thread.join();
  }
};

TransferMemoryPool::TransferMemoryPool() : impl_(std::make_unique<Impl>()) {}
TransferMemoryPool::~TransferMemoryPool() = default;

TransferMemoryPool& TransferMemoryPool::shared() {
  // Never destroyed: Ganesh may free blocks during static destruction. At exit the guard stops the
  // timer and frees what is kept, returning its ledger charges, while the playback cache (made
  // first, so destroyed after the guard) and the driver (whose finalizers run after every static
  // destructor) still exist; blocks freed later are released without a charge.
  static auto* pool = new TransferMemoryPool;
  static const struct Stop final {
    Stop() { (void)core::PlaybackCache::instance(); }
    ~Stop() { pool->shutdown(); }
  } stop;
  return *pool;
}

std::optional<VkResult> TransferMemoryPool::allocate(const std::shared_ptr<const TransferDevice>& device, VkBuffer buffer,
    Usage usage, std::uint32_t flags, skgpu::VulkanBackendMemory* memory) {
  if (!device || !transfer_usage(usage) || (flags & skgpu::VulkanMemoryAllocator::kProtected_AllocationPropertyFlag)) return {};
  VkMemoryRequirements required{};
  vkGetBufferMemoryRequirements(device->device, buffer, &required);
  if (required.size < kTransferReuseBytes) return {};
  const auto type = transfer_memory_type(device->memory, required.memoryTypeBits, usage);
  if (!type) return {};
  std::shared_ptr<void> charge;  // a reused block's charge, returned outside the lock
  {
    const std::scoped_lock lock(impl_->mutex);
    // The smallest kept block of this device and memory type that holds the buffer and wastes at most
    // a quarter of it. Blocks start at offset 0, which meets every alignment.
    Block* best{};
    for (auto* block : impl_->kept)
      if (block->device->device == device->device && block->type == *type && block->size >= required.size &&
          block->size - required.size <= required.size / 4 && (!best || block->size < best->size))
        best = block;
    if (best) {
      std::erase(impl_->kept, best);
      impl_->kept_bytes -= best->size;
      impl_->used_bytes += best->size;
      best->kept = false;
      charge = std::move(best->charge);
      ++impl_->reused;
      *memory = Impl::handle(best);
      return VK_SUCCESS;
    }
  }
  auto block = create_block(device, *type, block_size(required.size));
  if (!block) return {};
  const std::scoped_lock lock(impl_->mutex);
  *memory = Impl::handle(block.get());
  impl_->used_bytes += block->size;
  ++impl_->created;
  // Upload demand outgrew the kept blocks: 4K playback from RAM needs its upload staging bands for
  // two or three frames at once and reached that only over its first second, each new band allocating
  // 5-7 ms inside the presentation flush. Create more like it ahead on the pool thread; unused,
  // they expire like any kept block.
  if (usage == Usage::kTransfersFromCpuToGpu && !impl_->exiting) {
    impl_->upload_device = device; impl_->upload_type = *type; impl_->upload_size = block->size;
    impl_->queue_spares(device, *type, block->size, kTransferSpares);
  }
  impl_->blocks.emplace(*memory, std::move(block));
  return VK_SUCCESS;
}

bool TransferMemoryPool::owns(const skgpu::VulkanBackendMemory& memory) const {
  const std::scoped_lock lock(impl_->mutex);
  return impl_->find(memory) != nullptr;
}

void TransferMemoryPool::free(const skgpu::VulkanBackendMemory& memory) {
  VkDeviceSize size{};
  bool exiting{}, device_local{};
  {
    const std::scoped_lock lock(impl_->mutex);
    auto* block = impl_->find(memory);
    if (!block || block->kept) return;
    size = block->size;
    exiting = impl_->exiting;
    device_local = block->flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
  }
  // Kept memory is charged first (outside the pool lock: the ledger has its own), never evicting a frame,
  // to the ledger of the memory it is in: upload blocks are host memory on a discrete GPU. Charged to
  // the GPU, they were never kept while the playback cache filled its GPU limit, so each RAM-backed
  // frame of 4K playback allocated and freed an 80 MB staging buffer.
  auto charge = size <= kTransferReuseLimit && !exiting
      ? core::PlaybackCache::instance().reserve_if_free(size, device_local) : nullptr;
  std::vector<std::unique_ptr<Block>> freed;
  {
    const std::scoped_lock lock(impl_->mutex);
    auto* block = impl_->find(memory);
    if (!block || block->kept) return;
    impl_->used_bytes -= block->size;
    if (!charge || impl_->exiting) {
      if (size <= kTransferReuseLimit) ++impl_->uncharged;
      auto owned = std::move(impl_->blocks.at(memory));
      impl_->blocks.erase(memory);
      freed.push_back(std::move(owned));
    } else {
      // Oldest first out of the process-wide bounds.
      while (!impl_->kept.empty() && (impl_->kept.size() >= kTransferReuseCount ||
                                      impl_->kept_bytes + size > kTransferReuseLimit))
        freed.push_back(impl_->take(impl_->kept.front()));
      block->kept = true;
      block->since = Clock::now();
      block->charge = std::move(charge);
      impl_->kept.push_back(block);
      impl_->kept_bytes += size;
      if (!impl_->thread.joinable()) impl_->thread = std::thread([impl = impl_.get()] { impl->run(); });
      impl_->timer.notify_all();
    }
  }
  for (auto& block : freed) destroy(std::move(block));
}

void TransferMemoryPool::info(const skgpu::VulkanBackendMemory& memory, skgpu::VulkanAlloc* allocation) const {
  const std::scoped_lock lock(impl_->mutex);
  const auto* block = impl_->find(memory);
  if (!block) return;
  std::uint32_t flags{};
  if (block->flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) flags |= skgpu::VulkanAlloc::kMappable_Flag;
  if (!(block->flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) flags |= skgpu::VulkanAlloc::kNoncoherent_Flag;
  allocation->fMemory = block->memory;
  allocation->fOffset = 0;
  allocation->fSize = block->size;
  allocation->fFlags = flags;
  allocation->fBackendMemory = memory;
}

void* TransferMemoryPool::map(const skgpu::VulkanBackendMemory& memory) const {
  const std::scoped_lock lock(impl_->mutex);
  const auto* block = impl_->find(memory);
  return block ? block->mapped : nullptr;
}

VkResult TransferMemoryPool::flush(const skgpu::VulkanBackendMemory& memory, VkDeviceSize offset, VkDeviceSize size) const {
  const std::scoped_lock lock(impl_->mutex);
  const auto* block = impl_->find(memory);
  if (!block || (block->flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) return VK_SUCCESS;
  const auto range = atom_range(*block, offset, size);
  return range.size ? vkFlushMappedMemoryRanges(block->device->device, 1, &range) : VK_SUCCESS;
}

VkResult TransferMemoryPool::invalidate(const skgpu::VulkanBackendMemory& memory, VkDeviceSize offset, VkDeviceSize size) const {
  const std::scoped_lock lock(impl_->mutex);
  const auto* block = impl_->find(memory);
  if (!block || (block->flags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) return VK_SUCCESS;
  const auto range = atom_range(*block, offset, size);
  return range.size ? vkInvalidateMappedMemoryRanges(block->device->device, 1, &range) : VK_SUCCESS;
}

TransferPoolUsage TransferMemoryPool::usage() const {
  const std::scoped_lock lock(impl_->mutex);
  return {impl_->kept.size(), impl_->blocks.size() - impl_->kept.size(), impl_->kept_bytes, impl_->used_bytes,
          impl_->created, impl_->reused, impl_->released, impl_->uncharged};
}

void TransferMemoryPool::prepare_uploads() {
  const std::scoped_lock lock(impl_->mutex);
  const auto device = impl_->upload_device.lock();
  if (!device || impl_->exiting) return;
  const auto type = impl_->upload_type;
  const auto size = impl_->upload_size;
  // Blocks the next upload of that kind can take (the reuse rule of allocate()), kept or being created.
  const auto ready = std::ranges::count_if(impl_->kept, [&](const Block* block) {
    return block->device->device == device->device && block->type == type && block->size >= size && block->size - size <= size / 4;
  }) + std::ranges::count_if(impl_->spares, [&](const Impl::Spare& spare) {
    return spare.device->device == device->device && spare.type == type && spare.size == size;
  });
  if (ready < kTransferSpares) impl_->queue_spares(device, type, size, kTransferSpares - int(ready));
}

void TransferMemoryPool::shutdown() {
  impl_->stop();
  release_kept();
}

void TransferMemoryPool::release_kept() {
  std::vector<std::unique_ptr<Block>> freed;
  {
    std::unique_lock lock(impl_->mutex);
    // Also no spare requested before this call: none is kept after it.
    impl_->spares.clear();
    ++impl_->spare_epoch;
    impl_->timer.wait(lock, [&] { return !impl_->spare_running; });
    while (!impl_->kept.empty()) freed.push_back(impl_->take(impl_->kept.front()));
  }
  for (auto& block : freed) destroy(std::move(block));
}
}  // namespace vecto::renderer::linux_platform
