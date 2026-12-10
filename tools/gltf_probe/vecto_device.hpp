#pragma once
#include <backend/platforms/VulkanPlatform.h>
#include <memory>
namespace vecto::gltf_probe {
class VectoDevice final {
public:
    VectoDevice();
    ~VectoDevice();
    filament::backend::VulkanPlatform::VulkanSharedContext shared() const;
    uint32_t consumer_index() const;
private:
    struct State;
    std::unique_ptr<State> state_;
};
}
