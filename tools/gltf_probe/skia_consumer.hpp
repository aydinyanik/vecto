#pragma once
#include "gpu_resources.hpp"
#include <memory>
#include <vector>

namespace vecto::gltf_probe {
// Synthetic paint verifies the GPU boundary; it is not Vecto document painting.
class SkiaConsumer final {
public:
    SkiaConsumer(VkInstance instance, VkPhysicalDevice physical, VkDevice device,
                 VkQueue queue, uint32_t family, const Image& image, VkExtent2D extent);
    ~SkiaConsumer();
    void draw();
    void verify_cached_paint();
    std::vector<uint16_t> capture();
    void verify(); // Offline diagnostic only, after producer/consumer drain.
private:
    struct State;
    std::unique_ptr<State> state_;
};
}
