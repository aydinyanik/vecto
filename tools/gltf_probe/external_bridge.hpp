#pragma once
#include "gpu_resources.hpp"
#include <memory>
#include "include/core/SkImage.h"
#include <vector>
namespace vecto::gltf_probe {
// Probe only: caller thread owns production Ganesh; driver thread owns imported handles.
class ExternalBridge final {
public:
    ExternalBridge(VkExtent2D, const std::function<std::shared_ptr<void>(VkDeviceSize)>&);
    ~ExternalBridge();
    void import(VkPhysicalDevice, VkDevice, uint32_t);
    void record(VkCommandBuffer, VkImage, unsigned);
    VkSemaphore released(unsigned) const;
    VkSemaphore ready(unsigned) const;
    void publish(unsigned, bool discard, uint64_t epoch);
    bool pending(unsigned) const;
    void defer_to_retirement();
    void consume(uint64_t epoch); // UI thread only; never under the platform mutex.
    void destroy_imports(); // Driver thread, after copy fences finish.
    bool imports_destroyed() const;
    void retire(bool wait = true); // Caller thread, after imports are destroyed.
    std::vector<uint16_t> capture();
    void verify_cached_paint();
    sk_sp<SkImage> composed_image(bool edit = false); // UI thread, retained native composition.
    uint64_t accepted_request() const;
    uint64_t consumed_request() const;
    void verify_paint_cache() const;
private:
    struct State;
    std::unique_ptr<State> state_;
};
}
