#include "vulkan_resources.hpp"
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace vecto::renderer::gltf {
using namespace bluevk;
void require(bool condition,const char* message) { if(!condition)throw std::runtime_error(message); }
void checked(VkResult result,const char* operation) {
  if(result!=VK_SUCCESS)throw std::runtime_error(std::string(operation)+" (VkResult "+std::to_string(int(result))+")");
}
namespace {
uint32_t memory_type(VkPhysicalDevice physical, uint32_t bits, VkMemoryPropertyFlags required) {
    VkPhysicalDeviceMemoryProperties properties{};
    vkGetPhysicalDeviceMemoryProperties(physical, &properties);
    for (uint32_t i = 0; i < properties.memoryTypeCount; ++i)
        if ((bits & (1u << i)) && (properties.memoryTypes[i].propertyFlags & required) == required)
            return i;
    require(false, "Required memory type unavailable");
    return 0;
}
VkDeviceMemory allocate(VkPhysicalDevice physical, VkDevice device,
                        VkMemoryRequirements requirements, VkMemoryPropertyFlags flags) {
    VkMemoryAllocateInfo info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    info.allocationSize = requirements.size;
    info.memoryTypeIndex = memory_type(physical, requirements.memoryTypeBits, flags);
    VkDeviceMemory memory{};
    checked(vkAllocateMemory(device, &info, nullptr, &memory), "allocate memory");
    return memory;
}
}
Image make_image(VkPhysicalDevice physical, VkDevice device, VkExtent2D extent,
                 VkFormat format, VkImageUsageFlags usage,
                 const std::function<std::shared_ptr<void>(VkDeviceSize)>& reserve) {
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    info.imageType = VK_IMAGE_TYPE_2D; info.format = format;
    info.extent = {extent.width, extent.height, 1}; info.mipLevels = 1; info.arrayLayers = 1;
    info.samples = VK_SAMPLE_COUNT_1_BIT; info.tiling = VK_IMAGE_TILING_OPTIMAL;
    info.usage = usage; info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    Image image;
    checked(vkCreateImage(device, &info, nullptr, &image.image), "create image");
    VkMemoryRequirements requirements{};
    vkGetImageMemoryRequirements(device, image.image, &requirements);
    image.bytes = requirements.size;
    try { if (reserve) image.reservation=reserve(requirements.size); }
    catch (...) { vkDestroyImage(device,image.image,nullptr); throw; }
    try {
      image.memory = allocate(physical, device, requirements, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
      checked(vkBindImageMemory(device, image.image, image.memory, 0), "bind image");
    } catch (...) {destroy_image(device,image);throw;}
    return image;
}
Readback make_readback(VkPhysicalDevice physical, VkDevice device, VkDeviceSize size) {
    VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    info.size = size; info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    Readback buffer;
    checked(vkCreateBuffer(device, &info, nullptr, &buffer.buffer), "create readback buffer");
    VkMemoryRequirements requirements{};
    vkGetBufferMemoryRequirements(device, buffer.buffer, &requirements);
    buffer.bytes = requirements.size;
    buffer.memory = allocate(physical, device, requirements,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    checked(vkBindBufferMemory(device, buffer.buffer, buffer.memory, 0), "bind readback buffer");
    return buffer;
}
void destroy_image(VkDevice device, Image& image) {
    vkDestroyImage(device, image.image, nullptr);
    vkFreeMemory(device, image.memory, nullptr);
    image = {};
}
void destroy_readback(VkDevice device, Readback& buffer) {
    vkDestroyBuffer(device, buffer.buffer, nullptr);
    vkFreeMemory(device, buffer.memory, nullptr);
    buffer = {};
}
void barrier(VkCommandBuffer commands, VkImage image, VkImageLayout from, VkImageLayout to,
             VkAccessFlags source, VkAccessFlags destination) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = source; b.dstAccessMask = destination;
    b.oldLayout = from; b.newLayout = to;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image; b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
}
void wait_fence(VkDevice device, VkFence fence) {
    checked(vkWaitForFences(device, 1, &fence, VK_TRUE, 10'000'000'000ull), "bounded fence wait");
}
} // namespace vecto::renderer::gltf
