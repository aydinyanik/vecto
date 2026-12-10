#include "ring_platform.hpp"
#include "material_verify.hpp"
#include <filament/SwapChain.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace vecto::gltf_probe {
using namespace bluevk;
RingPlatform::Customization RingPlatform::getCustomization() const noexcept {
    Customization result;
    result.isSRGBSwapChainSupported = false;
    result.transitionSwapChainImageLayoutForPresent = false;
    result.flushAndWaitOnWindowResize = false;
    return result;
}
VkDevice RingPlatform::createVkDevice(VkDeviceCreateInfo const& info) noexcept {
    try {
        std::vector<const char*> extensions(info.ppEnabledExtensionNames,
            info.ppEnabledExtensionNames + info.enabledExtensionCount);
        const auto has = [&](const char* name) {
            return std::any_of(extensions.begin(), extensions.end(),
                [&](const char* value) { return std::strcmp(value, name) == 0; });
        };
        if (has(VK_KHR_DEPTH_STENCIL_RESOLVE_EXTENSION_NAME) &&
            !has(VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME)) {
            uint32_t count = 0;
            checked(vkEnumerateDeviceExtensionProperties(getPhysicalDevice(), nullptr, &count, nullptr),
                "enumerate extensions");
            std::vector<VkExtensionProperties> available(count);
            checked(vkEnumerateDeviceExtensionProperties(getPhysicalDevice(), nullptr, &count,
                available.data()), "read extensions");
            require(std::any_of(available.begin(), available.end(), [](const auto& extension) {
                return std::strcmp(extension.extensionName, VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME) == 0;
            }), "Required renderpass2 extension unavailable");
            extensions.push_back(VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME);
        }
        if (std::getenv("VECTO_GLTF_PROBE_EXTERNAL")) {
            extensions.push_back(VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME);
            extensions.push_back(VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME);
        }
        uint32_t count = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(getPhysicalDevice(), &count, nullptr);
        std::vector<VkQueueFamilyProperties> families(count);
        vkGetPhysicalDeviceQueueFamilyProperties(getPhysicalDevice(), &count, families.data());
        const uint32_t family = getGraphicsQueueFamilyIndex();
        require(family < families.size(), "Graphics family out of range");
        const uint32_t required_count = single_queue_ ? 1 : 2;
        require(families[family].queueCount >= required_count, "Insufficient queues for requested test");
        std::vector<VkDeviceQueueCreateInfo> queues(info.pQueueCreateInfos,
            info.pQueueCreateInfos + info.queueCreateInfoCount);
        std::array<float, 2> priorities{1.0f, 0.5f};
        bool found = false;
        for (auto& queue : queues) if (queue.queueFamilyIndex == family) {
            require(queue.flags == 0, "Protected queues are outside this probe");
            queue.queueCount = required_count; queue.pQueuePriorities = priorities.data(); found = true;
        }
        require(found && getGraphicsQueueIndex() == 0, "Unexpected producer queue contract");
        producer_queue = 0; consumer_queue = required_count - 1;
        auto adjusted = info;
        adjusted.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
        adjusted.ppEnabledExtensionNames = extensions.data();
        adjusted.pQueueCreateInfos = queues.data();
        return filament::backend::VulkanPlatform::createVkDevice(adjusted);
    } catch (...) { return VK_NULL_HANDLE; }
}
RingPlatform::Ring& RingPlatform::ring(SwapChainPtr handle) {
    for (auto& candidate : rings_) if (candidate.get() == handle) return *candidate;
    require(false, "Unknown ring handle");
    std::abort();
}
RingPlatform::SwapChainPtr RingPlatform::createSwapChain(void* token, uint64_t flags, VkExtent2D) {
    const std::lock_guard lock(state_mutex_);
    require(token && rings_.size() < 2, "Non-null token and at most two resize generations required");
    require(flags & filament::SwapChain::CONFIG_TRANSPARENT, "Transparent swapchain required");
    const auto extent = static_cast<Request*>(token)->extent;
    require(extent.width && extent.height && extent.width <= 2048 && extent.height <= 2048,
        "Probe extent outside bounded range");
    rings_.push_back(std::make_unique<Ring>());
    auto& r = *rings_.back(); current_ring_ = &r; r.extent = extent;
    const auto device = getDevice();
    vkGetDeviceQueue(device, getGraphicsQueueFamilyIndex(), consumer_queue, &r.consumer);
    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pool.queueFamilyIndex = getGraphicsQueueFamilyIndex();
    checked(vkCreateCommandPool(device, &pool, nullptr, &r.pool), "create consumer command pool");
    VkDeviceSize bytes = 0;
    for (auto& slot : r.slots) {
        slot.color = make_image(getPhysicalDevice(), device, extent, VK_FORMAT_R16G16B16A16_SFLOAT,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, target_reserve_);
        bytes += slot.color.bytes;
        VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        checked(vkCreateSemaphore(device, &semaphore, nullptr, &slot.relayed), "create relayed semaphore");
        checked(vkCreateSemaphore(device, &semaphore, nullptr, &slot.returned), "create return semaphore");
        VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        checked(vkCreateFence(device, &fence, nullptr, &slot.relay_complete), "create relay fence");
        checked(vkCreateFence(device, &fence, nullptr, &slot.consumer_complete), "create consumer fence");
        VkCommandBufferAllocateInfo commands{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        commands.commandPool = r.pool; commands.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        commands.commandBufferCount = 1;
        checked(vkAllocateCommandBuffers(device, &commands, &slot.commands), "allocate consumer commands");
    }
    r.depth = make_image(getPhysicalDevice(), device, extent, VK_FORMAT_D32_SFLOAT,
        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, target_reserve_);
    r.retained = make_image(getPhysicalDevice(), device, extent, VK_FORMAT_R16G16B16A16_SFLOAT,
        VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, target_reserve_);
    r.skia = std::make_unique<SkiaConsumer>(getInstance(), getPhysicalDevice(), device,
        r.consumer, getGraphicsQueueFamilyIndex(), r.retained, extent);
    bytes += r.depth.bytes + r.retained.bytes;
    #ifdef VECTO_PROBE_REAL_PAINT
    if (next_external_) {
        r.external=std::move(next_external_);
        r.external->import(getPhysicalDevice(),device,getGraphicsQueueFamilyIndex());
    }
#endif
    r.allocation_bytes = bytes;
    const auto total = image_bytes.fetch_add(bytes) + bytes;
    peak_image_bytes = std::max(peak_image_bytes.load(), total);
    return &r;
}
RingPlatform::SwapChainBundle RingPlatform::getSwapChainBundle(SwapChainPtr handle) {
    auto& r = ring(handle);
    SwapChainBundle bundle;
    bundle.colors = utils::FixedCapacityVector<VkImage>::with_capacity(3);
    for (const auto& slot : r.slots) bundle.colors.push_back(slot.color.image);
    bundle.depth = r.depth.image; bundle.colorFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    bundle.depthFormat = VK_FORMAT_D32_SFLOAT; bundle.extent = r.extent;
    return bundle;
}
VkResult RingPlatform::acquire(SwapChainPtr handle, ImageSyncData* data) {
    const std::lock_guard lock(state_mutex_);
    auto& r = ring(handle);
    for (uint32_t offset = 0; offset < r.slots.size(); ++offset) {
        const uint32_t i = (next_slot_ + offset) % 3;
        auto& slot = r.slots[i];
#ifdef VECTO_PROBE_REAL_PAINT
        if (r.external && r.external->pending(i)) continue;
#endif
        if (slot.acquired || std::chrono::steady_clock::now()<slot.reusable_after) continue;
        if (slot.in_flight) {
            const auto status = vkGetFenceStatus(getDevice(), slot.consumer_complete);
            if (status == VK_NOT_READY) continue;
            checked(status, "poll consumer fence");
            checked(vkGetFenceStatus(getDevice(), slot.relay_complete), "verify relay retirement");
            record_completion(slot);
            slot.in_flight = false;
        }
        checked(vkResetFences(getDevice(), 1, &slot.consumer_complete), "reset consumer fence");
        checked(vkResetFences(getDevice(), 1, &slot.relay_complete), "reset relay fence");
        data->imageIndex = i;
        data->imageReadySemaphore = slot.has_return ? slot.returned : VK_NULL_HANDLE;
        slot.acquired = true;
        next_slot_ = (i + 1) % 3; slot_mask.fetch_or(1u << i);
        return VK_SUCCESS;
    }
    ++acquire_stalls;
    return VK_NOT_READY;
}
void RingPlatform::record_consumer(Ring& r, Slot& slot, bool discard) {
    checked(vkResetCommandBuffer(slot.commands, 0), "reset consumer commands");
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    checked(vkBeginCommandBuffer(slot.commands, &begin), "begin consumer commands");
    if (!discard) {
        // Pinned v1.71.5 maps its color-attachment layout to Vulkan GENERAL.
        barrier(slot.commands, slot.color.image, VK_IMAGE_LAYOUT_GENERAL,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
        barrier(slot.commands, r.retained.image,
            r.retained_initialized ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, r.retained_initialized ? VK_ACCESS_SHADER_READ_BIT : 0,
            VK_ACCESS_TRANSFER_WRITE_BIT);
        VkImageCopy copy{};
        copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.dstSubresource = copy.srcSubresource; copy.extent = {r.extent.width, r.extent.height, 1};
        vkCmdCopyImage(slot.commands, slot.color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            r.retained.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        barrier(slot.commands, r.retained.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
        barrier(slot.commands, slot.color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_TRANSFER_READ_BIT,
            VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        r.retained_initialized = true;
    }
    #ifdef VECTO_PROBE_REAL_PAINT
    if (r.external) {
        barrier(slot.commands,slot.color.image,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_TRANSFER_READ_BIT,VK_ACCESS_TRANSFER_READ_BIT);
        r.external->record(slot.commands,slot.color.image,unsigned(&slot-r.slots.data()));
        barrier(slot.commands,slot.color.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL,
            VK_ACCESS_TRANSFER_READ_BIT,VK_ACCESS_COLOR_ATTACHMENT_READ_BIT|VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
    }
#endif
    checked(vkEndCommandBuffer(slot.commands), "end consumer commands");
}
VkResult RingPlatform::present(SwapChainPtr handle, uint32_t index, VkSemaphore finished) {
    std::unique_lock lock(state_mutex_);
    auto& r = ring(handle);
    require(index < r.slots.size() && finished, "Invalid presented slot or semaphore");
    auto& slot = r.slots[index];
    require(slot.acquired && !slot.in_flight, "Slot present without exclusive acquisition");
    const bool obsolete=submitted_epoch_.load()!=requested_epoch_.load();
    const bool discard = obsolete || (produced.load() + 1) % 5 == 0;
    if (obsolete) ++cancelled;
    record_consumer(r, slot, discard);
    const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    VkSubmitInfo relay{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    relay.waitSemaphoreCount = 1; relay.pWaitSemaphores = &finished;
    relay.pWaitDstStageMask = &wait_stage;
    relay.signalSemaphoreCount = 1; relay.pSignalSemaphores = &slot.relayed;
    // Executed on Filament's driver thread, the sole CPU owner of its queue.
    checked(vkQueueSubmit(getGraphicsQueue(), 1, &relay, slot.relay_complete), "submit producer relay");
    VkSubmitInfo consume{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    consume.waitSemaphoreCount = 1; consume.pWaitSemaphores = &slot.relayed;
    consume.pWaitDstStageMask = &wait_stage;
    consume.commandBufferCount = 1; consume.pCommandBuffers = &slot.commands;
    #ifdef VECTO_PROBE_REAL_PAINT
    const std::array<VkSemaphore,2> waits{slot.relayed,r.external ? r.external->released(index) : VK_NULL_HANDLE};
    const std::array<VkPipelineStageFlags,2> stages{wait_stage,wait_stage};
    VkSemaphore external_ready=r.external ? r.external->ready(index) : VK_NULL_HANDLE;
    if (r.external) {
        consume.waitSemaphoreCount=2; consume.pWaitSemaphores=waits.data(); consume.pWaitDstStageMask=stages.data();
        consume.signalSemaphoreCount=1; consume.pSignalSemaphores=&external_ready;
    }
#endif
    checked(vkQueueSubmit(r.consumer, 1, &consume, VK_NULL_HANDLE), "submit consumer copy");
#ifdef VECTO_PROBE_REAL_PAINT
    if (r.external) r.external->publish(index,discard,submitted_epoch_.load());
#endif
    // All queue submissions are serialized on this driver thread, including single-queue mode.
    // Skia samples after the copy barrier on the same consumer queue; no CPU pixel transfer.
    if (!discard) r.skia->draw();
    VkSubmitInfo release{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    release.signalSemaphoreCount = 1; release.pSignalSemaphores = &slot.returned;
    checked(vkQueueSubmit(r.consumer, 1, &release, slot.consumer_complete), "submit consumer completion");
    slot.request_ns=submitted_ns_.load(); slot.timing_recorded=false;
    slot.in_flight = true; slot.has_return = true; slot.acquired = false;
    if (const auto* hold=std::getenv("VECTO_GLTF_PROBE_HOLD_MS"))
        slot.reusable_after=std::chrono::steady_clock::now()+std::chrono::milliseconds(std::atoi(hold));
    if (discard) ++dropped; else ++copied;
    ++produced;
    lock.unlock();
    if (ready_callback_) ready_callback_();
    return VK_SUCCESS;
}
void RingPlatform::record_completion(Slot& slot) {
    if (!slot.in_flight || slot.timing_recorded || !slot.request_ns) return;
    const auto result=vkGetFenceStatus(getDevice(),slot.consumer_complete);
    if (result==VK_NOT_READY) return;
    checked(result,"poll timed consumer completion");
    const auto now=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (completion_ms_.size()==8192) report_latency(); // Emit a complete bounded block; retain every sample.
    require(completion_ms_.size()<8192,"Completion timing exceeded bounded sample count");
    completion_ms_.push_back(double(now-slot.request_ns)/1e6); slot.timing_recorded=true;
}
void RingPlatform::report_latency() {
    require(!completion_ms_.empty(),"No consumer completion timing samples");
    std::sort(completion_ms_.begin(),completion_ms_.end());
    std::printf("Headless admission-to-observed-fence latency: samples=%zu p50_ms=%.3f p95_ms=%.3f max_ms=%.3f (includes validation/polling; not UI visibility)\n",
        completion_ms_.size(),completion_ms_[completion_ms_.size()/2],
        completion_ms_[(completion_ms_.size()*95-1)/100],completion_ms_.back());
    completion_ms_.clear();
}
bool RingPlatform::can_render() {
    const std::unique_lock lock(state_mutex_,std::try_to_lock);
    if (!lock || !current_ring_) return false;
    for (auto& slot:current_ring_->slots) record_completion(slot);
    for (const auto& slot:current_ring_->slots) {
#ifdef VECTO_PROBE_REAL_PAINT
        if (current_ring_->external && current_ring_->external->pending(unsigned(&slot-current_ring_->slots.data()))) continue;
#endif
        if (slot.acquired || std::chrono::steady_clock::now()<slot.reusable_after) continue;
        if (!slot.in_flight) return true;
        const auto result=vkGetFenceStatus(getDevice(),slot.consumer_complete);
        if (result==VK_NOT_READY) continue;
        checked(result,"poll front-end admission fence");
        return true;
    }
    return false;
}
void RingPlatform::consume_external() {
#ifdef VECTO_PROBE_REAL_PAINT
    std::shared_ptr<ExternalBridge> bridge;
    {
        const std::unique_lock lock(state_mutex_,std::try_to_lock);
        if (!lock || !current_ring_) return;
        bridge=current_ring_->external;
    }
    if (bridge) bridge->consume(requested_epoch_.load());
#endif
}
bool RingPlatform::external_pending() {
#ifdef VECTO_PROBE_REAL_PAINT
    const std::lock_guard lock(state_mutex_);
    if (current_ring_ && current_ring_->external)
        for (unsigned n=0;n<3;++n) if (current_ring_->external->pending(n)) return true;
#endif
    return false;
}
void RingPlatform::drain() {
    require(!rings_.empty(), "Drain requires a live ring");
    for (auto& live_ring : rings_) for (auto& slot : live_ring->slots) if (slot.in_flight) {
        wait_fence(getDevice(), slot.consumer_complete);
        checked(vkGetFenceStatus(getDevice(), slot.relay_complete), "drained relay fence");
        record_completion(slot);
        slot.in_flight = false;
    }
}
void RingPlatform::report_memory(unsigned repetition) {
    uint32_t count=0;
    checked(vkEnumerateDeviceExtensionProperties(getPhysicalDevice(),nullptr,&count,nullptr),"query memory budget availability");
    std::vector<VkExtensionProperties> extensions(count);
    checked(vkEnumerateDeviceExtensionProperties(getPhysicalDevice(),nullptr,&count,extensions.data()),"read memory budget availability");
    const bool supported=std::any_of(extensions.begin(),extensions.end(),[](const auto& extension) {
        return std::strcmp(extension.extensionName,VK_EXT_MEMORY_BUDGET_EXTENSION_NAME)==0;
    });
    if (!supported) { std::printf("Memory checkpoint %u: device heap budget unavailable\n",repetition); return; }
    VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2};
    properties.pNext=&budget;
    vkGetPhysicalDeviceMemoryProperties2(getPhysicalDevice(),&properties);
    uint64_t usage=0, available=0;
    for (uint32_t i=0;i<properties.memoryProperties.memoryHeapCount;++i)
        if (properties.memoryProperties.memoryHeaps[i].flags&VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) {
            usage+=budget.heapUsage[i]; available+=budget.heapBudget[i];
        }
    // Driver estimates for this process, not exact Filament allocator accounting.
    // The available budget may vary with other applications (VK_EXT_memory_budget).
    std::printf("Memory checkpoint %u: process_device_local_usage=%llu device_local_budget=%llu target_bytes=%llu\n",
        repetition,static_cast<unsigned long long>(usage),static_cast<unsigned long long>(available),
        static_cast<unsigned long long>(image_bytes.load()));
}
void RingPlatform::verify_cached_paint() {
    const auto frames=produced.load();
    #ifdef VECTO_PROBE_REAL_PAINT
    if (current_ring_->external) current_ring_->external->verify_cached_paint(); else
#endif
    current_ring_->skia->verify_cached_paint();
    require(produced.load()==frames, "Cached painting triggered a Filament frame");
}
void RingPlatform::verify_clear() {
    require(current_ring_ != nullptr, "No current ring for offline inspection");
    auto& r = *current_ring_;
    require(r.retained_initialized, "No retained GPU image to inspect");
    r.skia->verify();
#ifdef VECTO_PROBE_REAL_PAINT
    if (r.external) {
        require(r.external->capture()==r.skia->capture(),"Cross-device F16 composition differs from private-device reference");
        std::printf("External exact F16 pixels: production canvas matches private-device composition %ux%u\n",r.extent.width,r.extent.height);
    }
#endif

    const auto device = getDevice();
    const VkDeviceSize bytes = VkDeviceSize(r.extent.width) * r.extent.height * 8;
    auto buffer = make_readback(getPhysicalDevice(), device, bytes);
    VkCommandBufferAllocateInfo allocation{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocation.commandPool = r.pool; allocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocation.commandBufferCount = 1;
    VkCommandBuffer commands{};
    checked(vkAllocateCommandBuffers(device, &allocation, &commands), "allocate diagnostic commands");
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    checked(vkBeginCommandBuffer(commands, &begin), "begin offline readback");
    barrier(commands, r.retained.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    VkBufferImageCopy copy{};
    copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    copy.imageExtent = {r.extent.width, r.extent.height, 1};
    vkCmdCopyImageToBuffer(commands, r.retained.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        buffer.buffer, 1, &copy);
    barrier(commands, r.retained.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_READ_BIT);
    checked(vkEndCommandBuffer(commands), "end offline readback");
    VkFenceCreateInfo fence_info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence fence{}; checked(vkCreateFence(device, &fence_info, nullptr, &fence), "create diagnostic fence");
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1; submit.pCommandBuffers = &commands;
    checked(vkQueueSubmit(r.consumer, 1, &submit, fence), "submit offline readback");
    wait_fence(device, fence);
    void* mapped{}; checked(vkMapMemory(device, buffer.memory, 0, bytes, 0, &mapped), "map offline readback");
    const auto* pixels = static_cast<const uint16_t*>(mapped);
    // Exact half-float representations of the fixed clear (2, 1/4, 1/8, 1/2).
    const std::array<uint16_t, 4> expected{0x4000, 0x3400, 0x3000, 0x3800};
    const bool scene_mode=std::getenv("VECTO_GLTF_PROBE_SCENE") != nullptr;
    if (scene_mode) {
        verify_material_pixels(std::span<const uint16_t>(pixels,size_t(bytes/2)));
        uint64_t transparent=0, opaque=0, edges=0;
        for (VkDeviceSize i=3;i<bytes/2;i+=4) {
            if (pixels[i]==0) ++transparent;
            else if (pixels[i]==0x3c00) ++opaque;
            else if (pixels[i]<0x3c00) ++edges;
            else require(false, "Scene alpha outside zero-to-one range");
        }
        require(transparent && opaque, "Scene lacks transparent background or opaque geometry");
        std::printf("Offline scene alpha: transparent=%llu opaque=%llu fractional=%llu\n",
            static_cast<unsigned long long>(transparent),static_cast<unsigned long long>(opaque),
            static_cast<unsigned long long>(edges));
        if (std::getenv("VECTO_GLTF_PROBE_MSAA")) require(edges>0, "Requested MSAA produced no fractional silhouette alpha");
    }
    for (VkDeviceSize i = 0; !scene_mode && i < bytes / 2; ++i) if (pixels[i] != expected[i % 4]) {
        std::fprintf(stderr, "Clear mismatch component %llu: %04x != %04x; pixel0=%04x,%04x,%04x,%04x\n",
            static_cast<unsigned long long>(i), pixels[i], expected[i % 4],
            pixels[0], pixels[1], pixels[2], pixels[3]);
        require(false, "F16 clear was not preserved");
    }
    vkUnmapMemory(device, buffer.memory);
    vkDestroyFence(device, fence, nullptr); vkFreeCommandBuffers(device, r.pool, 1, &commands);
    destroy_readback(device, buffer);
    std::printf("Offline F16 target checked: %ux%u, target allocations=%llu bytes\n", r.extent.width,
        r.extent.height, static_cast<unsigned long long>(image_bytes.load()));
}
void RingPlatform::destroy(SwapChainPtr handle) {
    const std::lock_guard lock(state_mutex_);
    auto& r = ring(handle);
    for (const auto& slot : r.slots) require(!slot.in_flight && !slot.acquired,
        "Caller must drain relays before requesting Filament swapchain destruction");
    const auto device = getDevice();
    for (auto& slot : r.slots) {
        vkDestroySemaphore(device, slot.relayed, nullptr); vkDestroySemaphore(device, slot.returned, nullptr);
        vkDestroyFence(device, slot.relay_complete, nullptr); vkDestroyFence(device, slot.consumer_complete, nullptr);
        destroy_image(device, slot.color);
    }
    #ifdef VECTO_PROBE_REAL_PAINT
    if (r.external) r.external->destroy_imports();
#endif
    r.skia.reset();
    destroy_image(device, r.depth); destroy_image(device, r.retained);
    vkDestroyCommandPool(device, r.pool, nullptr);
    image_bytes.fetch_sub(r.allocation_bytes);
    if (current_ring_ == &r) current_ring_ = nullptr;
    std::erase_if(rings_, [&](const auto& candidate) { return candidate.get() == handle; });
}
void RingPlatform::prepare_external(VkExtent2D extent) {
#ifdef VECTO_PROBE_REAL_PAINT
    if (std::getenv("VECTO_GLTF_PROBE_EXTERNAL")) {
        std::vector<std::shared_ptr<ExternalBridge>> retired;
        {
            const std::lock_guard lock(state_mutex_);
            std::erase_if(external_generations_,[&](auto& generation) {
                if (!generation->imports_destroyed()) return false;
                retired.push_back(generation); return true;
            });
            require(external_generations_.size()<2,"External exporter retirement exceeded two live generations");
        }
        // Offline setup/retirement may drain GPU callbacks, never holding the
        // driver/platform mutex while doing so. Only the UI owns this collection.
        for (auto& generation:retired) generation->retire();
        auto next=std::make_shared<ExternalBridge>(extent,target_reserve_);
        const std::lock_guard lock(state_mutex_);
        next_external_=std::move(next);
        external_generations_.push_back(next_external_);
    }
#else
    (void)extent;
#endif
}
void RingPlatform::defer_external_retirement() {
#ifdef VECTO_PROBE_REAL_PAINT
    if (current_ring_->external) current_ring_->external->defer_to_retirement();
#endif
}
void RingPlatform::retire_external(bool wait) {
#ifdef VECTO_PROBE_REAL_PAINT
    for (auto& generation:external_generations_) generation->retire(wait);
    external_generations_.clear();
#else
    (void)wait;
#endif
}
std::vector<uint16_t> RingPlatform::capture() {
#ifdef VECTO_PROBE_REAL_PAINT
    if (current_ring_->external) return current_ring_->external->capture();
#endif
    return current_ring_->skia->capture();
}
} // namespace vecto::gltf_probe
