#include "skia_video_image.hpp"
#include "include/core/SkImage.h"
#if defined(__linux__) || defined(_WIN32)
#include "application/video_host_frame.hpp"
#include "application/video_vulkan_frame.hpp"
#include "skia_color_processor.hpp"
#include "skia_working_color.hpp"
#include "skia_scratch_surface.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkData.h"
#include "include/core/SkPaint.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/vk/GrVkBackendSurface.h"
#include "include/gpu/ganesh/vk/GrVkTypes.h"
#include "linux/linux_vulkan_devices.hpp"
#include <algorithm>
#ifdef _WIN32
#include <windows.h>
#include <vulkan/vulkan_win32.h>
#else
#include <unistd.h>
#endif

namespace vecto::renderer::detail {
namespace {
#ifdef _WIN32
constexpr auto kImportHandleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
constexpr const char* kImportCheck = "vkGetMemoryWin32HandlePropertiesKHR";
#else
constexpr auto kImportHandleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
constexpr const char* kImportCheck = "vkGetMemoryFdKHR";
#endif
struct ImportedPlane final {
  VkDevice device{};
  VkImage image{};
  VkDeviceMemory memory{};
  std::shared_ptr<const application::VideoVulkanFrame> source;
  ~ImportedPlane() {
    if (image) vkDestroyImage(device, image, nullptr);
    if (memory) vkFreeMemory(device, memory, nullptr);
  }
};
sk_sp<SkImage> import_plane(GrDirectContext* context, VkDevice device,
    const std::shared_ptr<const application::VideoVulkanFrame>& source, unsigned index) {
  const auto& plane = source->planes[index];
  auto owner = std::make_unique<ImportedPlane>(); owner->device = device; owner->source = source;
  VkExternalMemoryImageCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
  external.handleTypes = kImportHandleType;
  VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO}; image.pNext = &external;
  image.imageType = VK_IMAGE_TYPE_2D; image.format = plane.format; image.extent = {plane.width, plane.height, 1};
  image.mipLevels = image.arrayLayers = 1; image.samples = VK_SAMPLE_COUNT_1_BIT;
  image.tiling = VK_IMAGE_TILING_OPTIMAL;
  image.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
  if (vkCreateImage(owner->device, &image, nullptr, &owner->image) != VK_SUCCESS) return {};
  VkMemoryRequirements requirements{}; vkGetImageMemoryRequirements(owner->device, owner->image, &requirements);
  if (requirements.size > plane.allocation_size || !(requirements.memoryTypeBits & (1U << plane.memory_type))) return {};
#ifdef _WIN32
  // Importing an NT handle does not take ownership; the source frame keeps it open.
  VkImportMemoryWin32HandleInfoKHR import{VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR};
  import.handleType = kImportHandleType;
  import.handle = static_cast<HANDLE>(plane.handle);
  if (!import.handle) return {};
#else
  VkImportMemoryFdInfoKHR import{VK_STRUCTURE_TYPE_IMPORT_MEMORY_FD_INFO_KHR};
  import.handleType = kImportHandleType; import.fd = dup(plane.fd);
  if (import.fd < 0) return {};
#endif
  VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
  dedicated.image = owner->image; dedicated.pNext = &import;
  VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  allocation.pNext = &dedicated; allocation.allocationSize = plane.allocation_size; allocation.memoryTypeIndex = plane.memory_type;
  if (vkAllocateMemory(owner->device, &allocation, nullptr, &owner->memory) != VK_SUCCESS) {
#ifndef _WIN32
    close(import.fd);
#endif
    return {};
  } // On Linux a successful import transfers ownership of the duplicated descriptor to Vulkan.
  if (vkBindImageMemory(owner->device, owner->image, owner->memory, 0) != VK_SUCCESS) return {};
  GrVkImageInfo info;
  info.fImage = owner->image; info.fAlloc.fMemory = owner->memory; info.fAlloc.fSize = plane.allocation_size;
  info.fImageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL; info.fFormat = plane.format;
  info.fImageUsageFlags = image.usage; info.fLevelCount = 1; info.fCurrentQueueFamily = VK_QUEUE_FAMILY_EXTERNAL;
  const auto texture = GrBackendTextures::MakeVk(plane.width, plane.height, info);
  const auto type = plane.format == VK_FORMAT_R8G8_UNORM ? kR8G8_unorm_SkColorType :
      plane.format == VK_FORMAT_R16G16_UNORM ? kR16G16_unorm_SkColorType :
      plane.format == VK_FORMAT_R16_UNORM ? kR16_unorm_SkColorType : kR8_unorm_SkColorType;
  return SkImages::BorrowTextureFrom(context, texture, kTopLeft_GrSurfaceOrigin, type, kOpaque_SkAlphaType, nullptr,
      [](void* resource) { delete static_cast<ImportedPlane*>(resource); }, owner.release());
}
// Host planes become raster images that the GPU canvas uploads when drawn.
sk_sp<SkImage> host_plane(const std::shared_ptr<const application::VideoHostFrame>& source, unsigned index) {
  const auto& plane = source->planes[index];
  const bool deep = source->color.bit_depth > 8;
  const auto type = plane.channels == 2 ? (deep ? kR16G16_unorm_SkColorType : kR8G8_unorm_SkColorType)
                                        : (deep ? kR16_unorm_SkColorType : kR8_unorm_SkColorType);
  auto* owner = new std::shared_ptr<const application::VideoHostFrame>(source);
  auto data = SkData::MakeWithProc(plane.bytes.data(), plane.bytes.size(), [](const void*, void* context) {
    delete static_cast<std::shared_ptr<const application::VideoHostFrame>*>(context);
  }, owner);
  return SkImages::RasterFromData(SkImageInfo::Make(int(plane.width), int(plane.height), type, kOpaque_SkAlphaType),
      std::move(data), plane.row_bytes);
}
// Converts decoded 4:2:0 planes (GPU-imported or host) into a working-space image.
sk_sp<SkImage> convert_planes(SkCanvas& canvas, const std::array<sk_sp<SkImage>, 3>& planes, unsigned plane_count,
    const application::VideoColor& encoding) {
  // Codes are normalized to 8-bit units (deep planes hold MSB-aligned samples).
  // SDR BT.709/601 stays sRGB-encoded for the shared OCIO input transform; PQ,
  // HLG and BT.2020 become linear light relative to 203 cd/m² white here.
  static const auto conversion = SkRuntimeEffect::MakeForShader(SkString(R"(
    uniform shader luma;
    uniform shader chroma;
    uniform shader chromaV;
    uniform float planar;
    uniform float fullRange;
    uniform float codeScale;
    uniform float fullScale;
    uniform float kr;
    uniform float kb;
    uniform float transfer;
    uniform float3x3 gamut;
    half4 main(float2 p) {
      float y = luma.eval(p).r * codeScale;
      float2 uv = chroma.eval(float2(p.x * 0.5 + 0.25, p.y * 0.5)).rg * codeScale;
      if (planar > 0.5) uv.y = chromaV.eval(float2(p.x * 0.5 + 0.25, p.y * 0.5)).r * codeScale;
      if (fullRange < 0.5) { y = (y - 16.0) / 219.0; uv = (uv - 128.0) / 224.0; }
      else { y /= fullScale; uv = (uv - 128.0) / fullScale; }
      float r = y + 2.0 * (1.0 - kr) * uv.y;
      float b = y + 2.0 * (1.0 - kb) * uv.x;
      float3 rgb = clamp(float3(r, (y - kr * r - kb * b) / (1.0 - kr - kb), b), 0.0, 1.0);
      if (transfer < -0.5) return half4(rgb, 1.0);
      if (transfer < 0.5) {
        rgb = mix(rgb / 12.92, pow((rgb + 0.055) / 1.055, float3(2.4)), step(0.04045, rgb));
      } else if (transfer < 1.5) {
        float3 q = pow(rgb, float3(1.0 / 78.84375));
        rgb = pow(max(q - 0.8359375, 0.0) / (18.8515625 - 18.6875 * q), float3(1.0 / 0.1593017578125)) * (10000.0 / 203.0);
      } else {
        float3 scene = mix(rgb * rgb / 3.0, (exp((rgb - 0.55991073) / 0.17883277) + 0.28466892) / 12.0, step(0.5, rgb));
        float luminance = dot(scene, float3(kr, 1.0 - kr - kb, kb));
        rgb = scene * (1000.0 * pow(max(luminance, 0.0), 0.2) / 203.0);
      }
      return half4(rgb * gamut, 1.0);
    }
  )")).effect;
  if (!conversion) return {};
  SkRuntimeShaderBuilder builder(conversion);
  const SkSamplingOptions sampling(SkFilterMode::kLinear);
  builder.child("luma") = planes[0]->makeRawShader(sampling);
  builder.child("chroma") = planes[1]->makeRawShader(sampling);
  builder.child("chromaV") = planes[plane_count == 3 ? 2 : 1]->makeRawShader(sampling);
  builder.uniform("planar") = plane_count == 3 ? 1.f : 0.f;
  builder.uniform("fullRange") = encoding.full_range ? 1.f : 0.f;
  builder.uniform("codeScale") = encoding.bit_depth > 8 ? 65535.f / 256.f : 255.f;
  builder.uniform("fullScale") = float((1U << encoding.bit_depth) - 1) / float(1U << (encoding.bit_depth - 8));
  builder.uniform("kr") = encoding.kr; builder.uniform("kb") = encoding.kb;
  builder.uniform("transfer") = !encoding.hdr() ? -1.f : float(int(encoding.transfer));
  const auto gamut = application::video_gamut(encoding);
  builder.uniform("gamut").set(gamut.m, 9);
  const auto info = working_info(planes[0]->width(), planes[0]->height());
  auto working = canvas.makeSurface(info);
  if (!working) return {};
  SkPaint paint; paint.setShader(builder.makeShader());
  if (!paint.getShader()) return {};
  if (encoding.hdr()) {
    working->getCanvas()->drawPaint(paint);
    return working->makeImageSnapshot();
  }
  // The encoded intermediate's snapshot only feeds the working draw below.
  auto encoded = scratch_surface(canvas, info, ScratchSurfaceSite::video_encoded);
  if (!encoded) return {};
  encoded->getCanvas()->drawPaint(paint);
  static const SkiaColorProcessor processor{color::Processor(color::Direction::srgb_to_working)};
  paint.setShader(processor.shader(encoded->makeImageSnapshot()));
  if (!paint.getShader()) return {};
  working->getCanvas()->drawPaint(paint);
  return working->makeImageSnapshot();
}
}  // namespace
sk_sp<SkImage> video_image(SkCanvas& canvas, const std::shared_ptr<const core::ExternalImage>& external) {
  if (const auto host = std::dynamic_pointer_cast<const application::VideoHostFrame>(external)) {
    std::array<sk_sp<SkImage>, 3> planes;
    for (unsigned i = 0; i < host->plane_count; ++i) if (!(planes[i] = host_plane(host, i))) return {};
    return convert_planes(canvas, planes, host->plane_count, host->color);
  }
  const auto source = std::dynamic_pointer_cast<const application::VideoVulkanFrame>(external);
  auto* context = GrAsDirectContext(canvas.recordingContext());
  if (!source || !context || context->backend() != GrBackendApi::kVulkan) return {};
  const auto devices = find_vulkan_devices(*context);
  // The renderer device must have the platform's external memory extension enabled.
  if (!devices || !vkGetDeviceProcAddr(devices->device, kImportCheck)) return {};
  VkPhysicalDeviceIDProperties id{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
  VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
  properties.pNext = &id; vkGetPhysicalDeviceProperties2(devices->physical, &properties);
  if (!std::equal(source->device_uuid.begin(), source->device_uuid.end(), id.deviceUUID)) return {};
  std::array<sk_sp<SkImage>, 3> planes;
  for (unsigned i = 0; i < source->plane_count; ++i) {
    planes[i] = import_plane(context, devices->device, source, i);
    if (!planes[i]) return {};
  }
  return convert_planes(canvas, planes, source->plane_count, source->color);
}
} // namespace vecto::renderer::detail
#else
namespace vecto::renderer::detail {
sk_sp<SkImage> video_image(SkCanvas&, const std::shared_ptr<const core::ExternalImage>&) { return {}; }
}
#endif
