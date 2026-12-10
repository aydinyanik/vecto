#pragma once
#include "linux_vulkan_devices.hpp"
#include <memory>
namespace vecto::solid { class RenderBudget; }
namespace vecto::renderer::particles3d {
struct Slot;
class BufferPool;
// Stable live indices and indirect arguments; checkpoint channels stay immutable.
bool record_live_compaction(VulkanDevices,VkPipelineLayout,VkPipeline,Slot&,
    const std::shared_ptr<solid::RenderBudget>&,const std::shared_ptr<BufferPool>&,bool counter_snapshot);
// Caller has observed fence completion. Copies only the small counter block.
void collect_live_counter(Slot&);
}
