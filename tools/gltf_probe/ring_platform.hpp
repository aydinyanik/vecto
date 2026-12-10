#pragma once
#include "gpu_resources.hpp"
#ifdef VECTO_PROBE_REAL_PAINT
#include "external_bridge.hpp"
#endif
#include "skia_consumer.hpp"
#include <backend/platforms/VulkanPlatform.h>
#include <array>
#include <chrono>
#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

namespace vecto::gltf_probe {
// Fixed-setting technical probe. No authored document state or interactive readback.
class RingPlatform final : public filament::backend::VulkanPlatform {
public:
    explicit RingPlatform(bool single_queue) : single_queue_(single_queue) {}
    void set_target_budget(std::function<std::shared_ptr<void>(VkDeviceSize)> reserve) { target_reserve_=std::move(reserve); }
    void set_shared_queues(uint32_t producer, uint32_t consumer) { producer_queue=producer; consumer_queue=consumer; }
    struct Request { VkExtent2D extent; };
    Customization getCustomization() const noexcept override;
    SwapChainPtr createSwapChain(void* token, uint64_t flags, VkExtent2D extent) override;
    SwapChainBundle getSwapChainBundle(SwapChainPtr handle) override;
    VkResult acquire(SwapChainPtr handle, ImageSyncData* data) override;
    VkResult present(SwapChainPtr handle, uint32_t index, VkSemaphore finished) override;
    bool hasResized(SwapChainPtr) override { return false; }
    bool isProtected(SwapChainPtr) override { return false; }
    VkResult recreate(SwapChainPtr) override { return VK_ERROR_OUT_OF_DATE_KHR; }
    void destroy(SwapChainPtr handle) override;
    // Main-thread, offline phase only: after Engine::flushAndWait, before destroy(swapchain).
    void drain();
    // Nonblocking front-end admission, with at most one admitted frame pending.
    bool can_render(); // Worker admission only; never touches production Ganesh.
    void consume_external(); // UI owner, nonblocking; no platform lock during Ganesh work.
    bool external_pending();
    void set_ready_callback(std::function<void()> callback) { ready_callback_=std::move(callback); }
    void set_request_epoch(uint64_t epoch) { requested_epoch_.store(epoch); }
    void prepare_frame(uint64_t epoch) { prepare_frame(); submitted_epoch_.store(epoch); }
    void prepare_frame() {
        submitted_epoch_=requested_epoch_.load();
        submitted_ns_=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    void invalidate_request() { ++requested_epoch_; }
    void verify_clear();
    void prepare_external(VkExtent2D extent);
    void retire_external(bool wait = true);
#ifdef VECTO_PROBE_REAL_PAINT
    std::shared_ptr<ExternalBridge> external_bridge() const { return external_generations_.back(); } // UI setup/ownership only.
#endif
    void defer_external_retirement();
    void verify_cached_paint();
    void report_memory(unsigned repetition);
    void report_latency();
    std::vector<uint16_t> capture();
    std::atomic<uint64_t> produced{}, copied{}, dropped{}, cancelled{}, acquire_stalls{}, image_bytes{}, peak_image_bytes{};
    std::atomic<uint32_t> producer_queue{}, consumer_queue{}, slot_mask{};
protected:
    VkDevice createVkDevice(VkDeviceCreateInfo const& info) noexcept override;
    ExtensionSet getSwapchainInstanceExtensions() const override { return {}; }
    SurfaceBundle createVkSurfaceKHR(void*, VkInstance, uint64_t) const noexcept override { return {}; }
private:
    struct Slot {
        Image color;
        VkSemaphore relayed{}, returned{};
        VkFence relay_complete{}, consumer_complete{};
        VkCommandBuffer commands{};
        bool in_flight{}, has_return{}, acquired{};
        std::chrono::steady_clock::time_point reusable_after{};
        int64_t request_ns{};
        bool timing_recorded{};
    };
    struct Ring final : filament::backend::Platform::SwapChain {
        std::array<Slot, 3> slots;
        Image depth, retained;
        VkExtent2D extent{};
        VkCommandPool pool{};
        VkQueue consumer{};
        bool retained_initialized{};
        std::unique_ptr<SkiaConsumer> skia;
#ifdef VECTO_PROBE_REAL_PAINT
        std::shared_ptr<ExternalBridge> external;
#endif
        VkDeviceSize allocation_bytes{};
    };
    Ring& ring(SwapChainPtr handle);
    void record_consumer(Ring& r, Slot& slot, bool discard);
    void record_completion(Slot& slot);
    std::atomic<uint64_t> requested_epoch_{}, submitted_epoch_{};
    std::atomic<int64_t> submitted_ns_{};
    std::vector<double> completion_ms_;
    uint32_t next_slot_{};
    bool single_queue_;
#ifdef VECTO_PROBE_REAL_PAINT
    std::shared_ptr<ExternalBridge> next_external_;
    std::vector<std::shared_ptr<ExternalBridge>> external_generations_;
#endif
    std::function<std::shared_ptr<void>(VkDeviceSize)> target_reserve_;
    std::function<void()> ready_callback_; // Set before engine startup; cleared after driver shutdown.
    std::mutex state_mutex_;
    std::vector<std::unique_ptr<Ring>> rings_;
    Ring* current_ring_{};
};
} // namespace vecto::gltf_probe
