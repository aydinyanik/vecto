#include "vecto_device.hpp"
#include "gpu_resources.hpp"
#include "renderer/linux/linux_vulkan_context.hpp"
#include <cstdio>
namespace vecto::gltf_probe {
struct VectoDevice::State {
    renderer::linux_platform::OffscreenVulkanQueue producer, consumer;
};
VectoDevice::VectoDevice() : state_(std::make_unique<State>()) {
    std::string error;
    auto producer=renderer::linux_platform::lease_offscreen_queue(error);
    require(bool(producer),error.c_str());
    auto consumer=renderer::linux_platform::lease_offscreen_queue(error);
    require(bool(consumer),error.c_str());
    require(producer->device==consumer->device && producer->index!=consumer->index && producer->index && consumer->index,
        "Production queue leases overlap or target different devices");
    // This host's process device requests four queues; zero remains reserved for canvas.
    auto remaining=renderer::linux_platform::lease_offscreen_queue(error);
    require(bool(remaining), "Expected third offscreen lease on qualification host");
    auto exhausted=renderer::linux_platform::lease_offscreen_queue(error);
    require(!exhausted && !error.empty(), "Queue exhaustion did not reject safely");
    const auto released_index=remaining->index;
    remaining.reset();
    auto reused=renderer::linux_platform::lease_offscreen_queue(error);
    require(reused && reused->index==released_index,"Released production queue lease was not reusable");
    state_->producer=std::move(*producer); state_->consumer=std::move(*consumer);
    std::printf("Production queue leases verified: producer=%u consumer=%u exhaustion/reuse safe\n",
        state_->producer.index,state_->consumer.index);
}
VectoDevice::~VectoDevice() = default;
filament::backend::VulkanPlatform::VulkanSharedContext VectoDevice::shared() const {
    filament::backend::VulkanPlatform::VulkanSharedContext context;
    const auto& lease=state_->producer;
    context.instance=lease.instance; context.physicalDevice=lease.physical; context.logicalDevice=lease.device;
    context.graphicsQueueFamilyIndex=lease.family; context.graphicsQueueIndex=lease.index;
    return context;
}
uint32_t VectoDevice::consumer_index() const { return state_->consumer.index; }
}
