#pragma once
#include <bluevk/BlueVK.h>
#include <cstdint>
#include <memory>
#include <functional>

namespace vecto::renderer::gltf {
void require(bool condition, const char* message);
void checked(VkResult result, const char* operation);
struct Image {
    VkImage image{};
    VkDeviceMemory memory{};
    VkDeviceSize bytes{};
    std::shared_ptr<void> reservation;
};
struct Readback {
    VkBuffer buffer{};
    VkDeviceMemory memory{};
    VkDeviceSize bytes{};
};
Image make_image(VkPhysicalDevice physical, VkDevice device, VkExtent2D extent,
                 VkFormat format, VkImageUsageFlags usage,
                 const std::function<std::shared_ptr<void>(VkDeviceSize)>& reserve = {});
Readback make_readback(VkPhysicalDevice physical, VkDevice device, VkDeviceSize size);
void destroy_image(VkDevice device, Image& image);
void destroy_readback(VkDevice device, Readback& buffer);
void barrier(VkCommandBuffer commands, VkImage image, VkImageLayout from, VkImageLayout to,
             VkAccessFlags source, VkAccessFlags destination);
void wait_fence(VkDevice device, VkFence fence);
} // namespace vecto::renderer::gltf
