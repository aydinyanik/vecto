#pragma once
#include <vulkan/vulkan.h>
#include <array>
#include <cstdint>
#include <vector>
struct spa_buffer;

namespace vecto::application {
void recording_vk_check(VkResult result, const char* operation);
VkFormat recording_vk_format(std::uint32_t spa_format);
std::vector<VkDrmFormatModifierPropertiesEXT> recording_modifiers(VkPhysicalDevice device, VkFormat format);
int recording_drm_node(VkPhysicalDevice device);

class RecordingDmaImage final {
 public:
  RecordingDmaImage(VkPhysicalDevice physical, VkDevice device, VkFormat format,
      std::uint64_t modifier, unsigned width, unsigned height, unsigned planes,
      const spa_buffer& buffer, int drm_node);
  ~RecordingDmaImage();
  RecordingDmaImage(const RecordingDmaImage&) = delete;
  void release(); // Only after the GPU fence completed; signals an explicit timeline.
  VkImage image{};
  VkImageView view{};
  std::array<VkSemaphore, 4> acquire{};
  unsigned acquire_count{};
 private:
  void cleanup() noexcept;
  void import_fence(int fd);
  VkDevice device_{};
  std::array<VkDeviceMemory, 4> memory_{};
  int drm_node_{-1};
  std::array<std::uint32_t, 2> sync_{};
  std::uint64_t release_point_{};
  bool release_armed_{};
};
} // namespace vecto::application
