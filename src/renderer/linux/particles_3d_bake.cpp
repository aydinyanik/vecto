// Disk cache bake (particles-3d.md 7.7, P3D-005): an explicit non-interactive job that simulates a
// System frame by frame on its own GPU context and reads every frame's state back. Each record
// keeps the used slots of the state channels and Trail rows, so replay draws them unchanged.
#include "../particles_3d_bake.hpp"
#include "linux_output_context.hpp"
#include "../skia_render_caches.hpp"
#include "particles_3d_bake_impl.hpp"
#include "particles_3d_vulkan.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include "include/gpu/ganesh/GrDirectContext.h"
#include <cstring>
#include <optional>
#include <stdexcept>

namespace vecto::renderer {
namespace {
void check(bool ok, const char* message) {
  if (!ok) throw std::runtime_error(message);
}
} // namespace

Particle3DBaker::Particle3DBaker() : impl_(std::make_unique<Impl>()) {
  auto& self = *impl_;
  self.context = make_output_context();
  check(self.context != nullptr, "No GPU output context is available for baking");
  self.scope.emplace(self.caches, self.context.get());
  self.gpu = find_vulkan_devices(*self.context);
  check(self.gpu && self.gpu->queue, "3D particle baking needs a Vulkan device");
  self.cache = &self.caches.get<particles3d::Cache>();
  self.budget = self.caches.render_budget(self.gpu->render_budget);
  check(self.cache->prepare(*self.gpu, self.budget, true) == particles3d::Cache::Readiness::ready,
        "The 3D particle GPU programs could not be prepared");
}
Particle3DBaker::~Particle3DBaker() {
  if (impl_->gpu) (void)vkDeviceWaitIdle(impl_->gpu->device);
}

core::Particle3DCacheLayout Particle3DBaker::layout(const core::Particle3DFrame& particles, std::int64_t first_frame, double fps) {
  return {particles3d::state_words(particles), particles3d::trail_words(particles), first_frame, fps, particles.origin,
          particles.owner};
}

core::Particle3DCacheFrame Particle3DBaker::bake(const std::shared_ptr<const core::Particle3DFrame>& evaluated) {
  auto& self = *impl_;
  const auto& particles = *evaluated;
  const auto& gpu = *self.gpu;
  auto& cache = *self.cache;
  core::Particle3DCacheFrame record;
  record.seconds = particles.seconds;
  record.tick = particles.completed_ticks;
  record.world_from_world = particles.output_from_world;
  record.world_from_local = particles.output_from_local;
  record.state_seconds = particles.completed_ticks ? std::as_const(particles.force_ticks)[particles.completed_ticks - 1].end
                                                   : particles.simulation_start;
  if (particles.runs.empty()) return record;  // Nothing born yet.
  if (particles.splat_births) check(cache.splat_records_staged(particles.splat_births, true), "Splat source unavailable");
  auto* slot = cache.acquire();
  check(slot != nullptr, "No GPU submission slot is free for baking");
  VkCommandBufferBeginInfo begin{};
  begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  check(vkBeginCommandBuffer(slot->command, &begin) == VK_SUCCESS, "GPU command recording failed");
  std::string diagnostic;
  bool uploaded{};
  if (particles.splat_births)
    check(cache.prepare_splat_births(*slot, particles, diagnostic, uploaded), "Splat births could not be prepared");
  auto& previous = self.histories[particles.owner.handle()];
  check(cache.simulate(*slot, evaluated, previous),
        "The 3D particle simulation does not fit the GPU memory budget; reduce Maximum Particles");
  const auto& state = *slot->state;
  const auto state_words = particles3d::state_words(particles), trail_words = particles3d::trail_words(particles);
  const auto state_bytes = VkDeviceSize(state_words) * state.count * sizeof(std::uint32_t);
  const auto trail_bytes = VkDeviceSize(trail_words) * state.count * sizeof(std::uint32_t);
  particles3d::Buffer readback;
  check(readback.allocate(gpu, state_bytes + trail_bytes + 16, true, self.budget),
        "The baked frame does not fit the GPU staging budget; reduce Maximum Particles");
  VkMemoryBarrier written{};
  written.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
  written.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
  written.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
  vkCmdPipelineBarrier(slot->command, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                       VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &written, 0, nullptr, 0, nullptr);
  const VkBufferCopy used{0, 0, 4};
  vkCmdCopyBuffer(slot->command, state.batches.buffer, readback.buffer, 1, &used);
  if (state_bytes) {
    const VkBufferCopy rows{0, 16, state_bytes};
    vkCmdCopyBuffer(slot->command, state.channels.buffer, readback.buffer, 1, &rows);
  }
  if (trail_bytes) {
    const VkBufferCopy rows{0, 16 + state_bytes, trail_bytes};
    vkCmdCopyBuffer(slot->command, state.trails.buffer, readback.buffer, 1, &rows);
  }
  VkMemoryBarrier host{};
  host.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
  host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
  host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
  vkCmdPipelineBarrier(slot->command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0,
                       nullptr, 0, nullptr);
  check(vkEndCommandBuffer(slot->command) == VK_SUCCESS, "GPU command recording failed");
  VkSubmitInfo submit{};
  submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
  submit.commandBufferCount = 1;
  submit.pCommandBuffers = &slot->command;
  check(vkQueueSubmit(gpu.queue, 1, &submit, slot->fence) == VK_SUCCESS, "GPU submission failed");
  slot->pending = true;
  check(vkWaitForFences(gpu.device, 1, &slot->fence, VK_TRUE, UINT64_MAX) == VK_SUCCESS, "The GPU stopped responding");
  void* mapped{};
  check(vkMapMemory(gpu.device, readback.memory, 0, VK_WHOLE_SIZE, 0, &mapped) == VK_SUCCESS, "GPU readback failed");
  const auto* words = static_cast<const std::uint32_t*>(mapped);
  // Keep the slots in use: rows are `count` words apart on the GPU, `slots` in the record.
  record.slot_count = std::min(words[0], state.count);
  const auto rows = std::size_t(state_words) + trail_words;
  record.words.resize(rows * record.slot_count);
  for (std::size_t row = 0; row < rows; ++row)
    std::memcpy(record.words.data() + row * record.slot_count, words + 4 + row * state.count,
                std::size_t(record.slot_count) * sizeof(std::uint32_t));
  vkUnmapMemory(gpu.device, readback.memory);
  previous = slot->state;
  cache.remember(previous);
  return record;
}
} // namespace vecto::renderer
