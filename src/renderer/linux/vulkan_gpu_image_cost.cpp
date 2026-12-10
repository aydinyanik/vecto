#include "../gpu_image_cost.hpp"
#include "linux_vulkan_devices.hpp"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/vk/GrVkBackendSurface.h"
#include "include/gpu/ganesh/vk/GrVkTypes.h"
namespace vecto::renderer {
namespace {
constexpr std::uint32_t nvidia_vendor = 0x10DE;
constexpr std::uint64_t mib = 1024 * 1024;
std::uint64_t round_up(std::uint64_t size, std::uint64_t step) { return (size + step - 1) / step * step; }
bool nvidia(GrDirectContext& context) {
  const auto devices = find_vulkan_devices(context);
  if (!devices || !devices->physical) return false;
  VkPhysicalDeviceProperties properties{};
  vkGetPhysicalDeviceProperties(devices->physical, &properties);
  return properties.vendorID == nvidia_vendor;
}
}  // namespace
// The allocation size is the driver's memory requirement, which already includes
// its row and tile padding. Skia gives every image its own dedicated allocation on
// NVIDIA Linux (GrVkCaps), and VMA does for any image over 2 MiB. On NVIDIA (driver
// 580, measured) a dedicated allocation occupies that requirement rounded up to
// 64 KiB, or to a 2 MiB multiple once it exceeds 2 MiB: a 516x516 F16 image needs
// 2.54 MiB and holds 4 MiB. Other vendors' rounding is unmeasured; they are
// charged the requirement.
std::uint64_t gpu_image_cost(GrDirectContext* context, const SkImage& image) {
  const auto estimate = estimated_gpu_image_cost(image);
  GrBackendTexture texture;
  GrVkImageInfo info{};
  if (!context || !SkImages::GetBackendTextureFromImage(&image, &texture, false) ||
      !GrBackendTextures::GetVkImageInfo(texture, &info) || info.fAlloc.fSize == 0) {
    return estimate;
  }
  auto size = std::uint64_t(info.fAlloc.fSize);
  if (nvidia(*context)) {
    size = round_up(size, size > 2 * mib ? 2 * mib : 64 * 1024);
  }
  return std::max(estimate, size);
}
}  // namespace vecto::renderer
