#include "linux_presenter_resources.hpp"
#include "../skia_resource_usage.hpp"
#include "linux_output_context.hpp"
#include "vulkan_transfer_reuse.hpp"
#include "include/gpu/ganesh/GrDirectContext.h"
#include <algorithm>
namespace vecto::renderer::linux_platform {
bool gpu_frames_idle(std::span<const PresenterFrameSlot> frames) {
  return std::none_of(frames.begin(),frames.end(),[](const auto& frame) { return frame.pending; });
}
VkResult wait_gpu_frame(VkDevice device, PresenterFrameSlot& frame, std::uint64_t timeout) {
  if (!frame.pending) return VK_SUCCESS;
  const auto status=vkWaitForFences(device,1,&frame.fence,VK_TRUE,timeout);
  if (status==VK_SUCCESS) frame.pending=false;
  return status;
}
VkResult wait_gpu_frames(VkDevice device, std::span<PresenterFrameSlot> frames, std::uint64_t timeout) {
  for (auto& frame:frames) {
    const auto status=wait_gpu_frame(device,frame,timeout);
    if (status!=VK_SUCCESS) return status;
  }
  return VK_SUCCESS;
}
VkResult poll_gpu_frames(VkDevice device, std::span<PresenterFrameSlot> frames) {
  bool busy=false;
  for (auto& frame:frames) {
    if (!frame.pending) continue;
    const auto status=vkGetFenceStatus(device,frame.fence);
    if (status==VK_SUCCESS) frame.pending=false;
    else if (status==VK_NOT_READY) busy=true;
    else return status;
  }
  return busy ? VK_NOT_READY : VK_SUCCESS;
}
PresenterResources canvas_resources(GrDirectContext* context, VkPhysicalDevice physical, bool memory_budget, bool app_textures) noexcept {
  PresenterResources result;
  if (context) {
    context->getResourceCacheUsage(&result.skia_resources,&result.skia_cache_bytes);
    result.skia_cache_limit=context->getResourceCacheLimit();
    result.skia_purgeable_bytes=context->getResourceCachePurgeableBytes();
    if (app_textures) { const auto all=skia_resource_bytes(*context); result.app_texture_bytes=all-std::min(all,result.skia_cache_bytes); }
  }
  if (physical) {
    VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{};
    budget.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT;
    VkPhysicalDeviceMemoryProperties2 memory{};
    memory.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2;
    if (memory_budget) memory.pNext = &budget;
    vkGetPhysicalDeviceMemoryProperties2(physical, &memory);
    VkPhysicalDeviceProperties device{}; vkGetPhysicalDeviceProperties(physical, &device);
    result.video_memory_shared = device.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
    for (std::uint32_t i = 0; i < memory.memoryProperties.memoryHeapCount; ++i) {
      if (!(memory.memoryProperties.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)) continue;
      result.local_video_budget += memory_budget ? budget.heapBudget[i] : memory.memoryProperties.memoryHeaps[i].size;
      result.local_video_bytes += memory_budget ? budget.heapUsage[i] : 0;
    }
    result.video_memory_available = result.local_video_budget != 0;
    const auto level = vulkan_allocation_level();
    result.local_video_peak_bytes = result.local_video_bytes + (level.recent_peak - level.live);
  }
  return result;
}
void prepare_playback_uploads() noexcept {
  try { TransferMemoryPool::shared().prepare_uploads(); } catch (...) {}  // spares only save time; uploads still allocate on demand
}
}
