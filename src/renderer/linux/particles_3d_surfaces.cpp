#include "particles_3d_surfaces.hpp"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <vector>

namespace vecto::renderer::particles3d {

std::optional<std::uint32_t> SurfacePool::first_word(const core::Particle3DSurfaceGrid* grid) const {
  const auto found = std::ranges::find_if(blocks, [&](const auto& block) { return block.first.get() == grid; });
  return found == blocks.end() ? std::nullopt : std::optional{found->second};
}

std::shared_ptr<const SurfacePool> SurfacePools::acquire(VulkanDevices gpu, const std::shared_ptr<solid::RenderBudget>& budget,
    const std::vector<std::shared_ptr<const core::Particle3DSurfaceGrid>>& needed, VkCommandBuffer command,
    std::unique_ptr<Buffer>& staging) {
  const auto holds = [&](const SurfacePool& pool) {
    return std::ranges::all_of(needed, [&](const auto& grid) { return pool.first_word(grid.get()).has_value(); });
  };
  for (auto it = pools_.begin(); it != pools_.end(); ++it) {
    if (!holds(**it)) continue;
    std::rotate(pools_.begin(), it, std::next(it));
    return pools_.front();
  }
  // Only what this submission reads.
  auto pool = std::make_shared<SurfacePool>();
  std::size_t words{};
  for (const auto& grid : needed) {
    if (!grid || grid->words.empty() || grid->gap_at > grid->words.size()) continue;
    // A posable grid's GPU-only words (its baked distances and scratch) are reserved, not uploaded.
    const auto size = grid->words.size() + std::size_t(grid->gap_words);
    if (words > UINT32_MAX - size) return nullptr;
    pool->blocks.push_back({grid, std::uint32_t(words)});
    words += size;
  }
  const auto bytes = std::max<std::size_t>(words, 1) * sizeof(std::uint32_t);
  pool->bytes = bytes;
  const auto allocate = [&] {
    staging = std::make_unique<Buffer>();
    pool->buffer = std::make_unique<Buffer>();
    return staging->allocate(gpu, bytes, true, budget) && pool->buffer->allocate(gpu, bytes, false, budget);
  };
  if (!allocate()) {
    // The budget refuses it: retained pools go first, then one retry.
    if (pools_.empty()) return nullptr;
    pools_.clear();
    if (!allocate()) return nullptr;
  }
  void* target{};
  if (vkMapMemory(gpu.device, staging->memory, 0, VK_WHOLE_SIZE, 0, &target) != VK_SUCCESS) return nullptr;
  auto* out = static_cast<std::uint32_t*>(target);
  std::vector<VkBufferCopy> copies;
  for (const auto& [grid, first] : pool->blocks) {
    const auto copy = [&](std::size_t from, std::size_t count, std::size_t to) {
      if (!count) return;
      std::memcpy(out + to, grid->words.data() + from, count * sizeof(std::uint32_t));
      copies.push_back({to * sizeof(std::uint32_t), to * sizeof(std::uint32_t), count * sizeof(std::uint32_t)});
    };
    copy(0, grid->gap_at, first);
    copy(grid->gap_at, grid->words.size() - grid->gap_at, std::size_t(first) + grid->gap_at + grid->gap_words);
  }
  vkUnmapMemory(gpu.device, staging->memory);
  if (!copies.empty())
    vkCmdCopyBuffer(command, staging->buffer, pool->buffer->buffer, std::uint32_t(copies.size()), copies.data());
  VkMemoryBarrier barrier{};
  barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
  barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
  barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
  vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &barrier, 0, nullptr,
      0, nullptr);
  pools_.insert(pools_.begin(), pool);
  constexpr std::size_t kRetainedPools = 4, kRetainedBytes = std::size_t{256} << 20;
  std::size_t retained = pool->bytes, kept = 1;
  while (kept < pools_.size() && kept < kRetainedPools && retained + pools_[kept]->bytes <= kRetainedBytes)
    retained += pools_[kept++]->bytes;
  pools_.resize(kept);
  return pool;
}

} // namespace vecto::renderer::particles3d
