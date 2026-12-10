#pragma once
#include "linux_vulkan_devices.hpp"
#include "spectral_kernels_spirv.hpp"
#include "include/core/SkRefCnt.h"
#include <array>
#include <cstddef>
#include <memory>
#include <vector>

class SkImage;
class SkSurface;
namespace vecto::renderer::spectral {
struct Buffer final {
  VkDevice device{};
  VkBuffer handle{};
  VkDeviceMemory memory{};
  VkDeviceSize size{};
  void* mapped{};
  ~Buffer();
  Buffer() = default;
  Buffer(const Buffer&) = delete;
  Buffer& operator=(const Buffer&) = delete;
};
struct Slot final {
  VkFence fence{};
  VkCommandBuffer command{};
  VkDescriptorPool descriptor_pool{};
  VkDescriptorSet descriptors{};
  VkImageView input_view{}, output_view{};
  VkFramebuffer framebuffer{};
  bool pending{};
  std::shared_ptr<Buffer> data,segments,tiles,connections;
  sk_sp<SkImage> input;
  sk_sp<SkSurface> output;
  Slot();
  ~Slot();
};
class VulkanCache final {
public:
  VulkanCache() = default;
  ~VulkanCache();
  VulkanCache(const VulkanCache&) = delete;
  VulkanCache& operator=(const VulkanCache&) = delete;
  [[nodiscard]] bool initialize(VulkanDevices);
  [[nodiscard]] Slot* acquire();
  [[nodiscard]] bool reserve(std::shared_ptr<Buffer>&,VkDeviceSize,VkBufferUsageFlags);
  [[nodiscard]] VkImageView view(VkImage,VkFormat) const;
  void release_images(Slot&);

  VulkanDevices gpu{};
  VkDescriptorSetLayout descriptors{};
  VkPipelineLayout layout{};
  VkPipeline trace{},beam{};
  VkRenderPass render_pass{};
  VkCommandPool commands{};
  VkSampler sampler{};
  VkDeviceSize alignment{256};
  // Ordered queue submissions reuse scratch storage after the preceding draw.
  // Slots retain older allocations only when growing a buffer with work in flight.
  std::shared_ptr<Buffer> data,segments,tiles,connections;
private:
  [[nodiscard]] bool pipelines();
  [[nodiscard]] bool graphics_pipeline();
  [[nodiscard]] VkShaderModule module(Kernel) const;
  void destroy(Slot&);
  std::vector<std::unique_ptr<Slot>> slots_;
};
void memory_barrier(VkCommandBuffer);
void image_barrier(VkCommandBuffer,VkImage,VkImageLayout before,VkImageLayout after);
} // namespace vecto::renderer::spectral
