#include "solid_vulkan_interop.hpp"
#include "linux_vulkan_context.hpp"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkImage.h"
#include "include/core/SkSurface.h"
#include "include/gpu/MutableTextureState.h"
#include "include/gpu/ganesh/GrBackendSemaphore.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/vk/GrVkBackendSemaphore.h"
#include "include/gpu/ganesh/vk/GrVkBackendSurface.h"
#include "include/gpu/ganesh/vk/GrVkTypes.h"
#include "include/gpu/vk/VulkanMutableTextureState.h"
#include <vulkan/vulkan.h>
#include <algorithm>
#if defined(_WIN32)
#include <windows.h>
#include <vulkan/vulkan_win32.h>
#else
#include <unistd.h>
#endif

namespace vecto::renderer::linux_platform {
namespace {
// Linux exports opaque file descriptors. Windows exports opaque NT handles, carried in
// the same int fields as their 32-bit value (kernel handles always fit 32 bits; see
// src/solid/render/external_handle.hpp, whose importer reads them back).
#if defined(_WIN32)
constexpr auto kExternalMemoryType=VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
constexpr auto kExternalSemaphoreType=VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT;
#else
constexpr auto kExternalMemoryType=VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_FD_BIT;
constexpr auto kExternalSemaphoreType=VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_FD_BIT;
#endif
void close_descriptor(int fd) noexcept {
#if defined(_WIN32)
  CloseHandle(LongToHandle(fd));
#else
  (void)close(fd);
#endif
}
constexpr VkFormat kFormat=VK_FORMAT_R16G16B16A16_SFLOAT;
std::shared_ptr<SharedVulkanContext> interop_context(std::string& error) {
  auto context=shared_canvas_context(error);
  if (context && !context->external_interop) {
    error="The Vulkan device cannot share memory with the path tracer";
    return {};
  }
  return context;
}
// One exportable image and its dedicated memory. Destroyed only after the GPU no
// longer uses it; importers hold the memory through their own descriptors.
struct Image final {
  VkDevice device{};
  VkImage image{};
  VkDeviceMemory memory{};
  VkDeviceSize bytes{};
  std::shared_ptr<void> reservation;
  VkImageUsageFlags usage{};
  unsigned width{}, height{};
  Image() = default;
  Image(const Image&) = delete;
  Image& operator=(const Image&) = delete;
  ~Image() {
    if (image) vkDestroyImage(device,image,nullptr);
    if (memory) vkFreeMemory(device,memory,nullptr);
  }
};
std::unique_ptr<Image> create_image(const SharedVulkanContext& context, unsigned width, unsigned height,
    VkImageUsageFlags usage, std::string& error,
    const std::function<std::shared_ptr<void>(std::size_t)>& admission = {}) {
  auto result=std::make_unique<Image>();
  result->device=context.device; result->usage=usage; result->width=width; result->height=height;
  VkExternalMemoryImageCreateInfo external{};
  external.sType=VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO;
  external.handleTypes=kExternalMemoryType;
  VkImageCreateInfo info{};
  info.sType=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
  info.pNext=&external; info.imageType=VK_IMAGE_TYPE_2D; info.format=kFormat; info.extent={width,height,1};
  info.mipLevels=1; info.arrayLayers=1; info.samples=VK_SAMPLE_COUNT_1_BIT; info.tiling=VK_IMAGE_TILING_OPTIMAL;
  info.usage=usage; info.sharingMode=VK_SHARING_MODE_EXCLUSIVE; info.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;
  if (vkCreateImage(context.device,&info,nullptr,&result->image)!=VK_SUCCESS) {
    error="Create path tracer image failed"; return {};
  }
  VkMemoryRequirements requirements{};
  vkGetImageMemoryRequirements(context.device,result->image,&requirements);
  if (admission) result->reservation=admission(requirements.size);
  VkPhysicalDeviceMemoryProperties memory{};
  vkGetPhysicalDeviceMemoryProperties(context.physical,&memory);
  std::uint32_t type=~0u;
  for (std::uint32_t n=0;n<memory.memoryTypeCount && type==~0u;++n)
    if ((requirements.memoryTypeBits&(1u<<n)) && (memory.memoryTypes[n].propertyFlags&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
      type=n;
  if (type==~0u) { error="No device-local memory for the path tracer"; return {}; }
  VkExportMemoryAllocateInfo export_info{};
  export_info.sType=VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO;
  export_info.handleTypes=kExternalMemoryType;
  VkMemoryDedicatedAllocateInfo dedicated{};
  dedicated.sType=VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO;
  dedicated.pNext=&export_info; dedicated.image=result->image;
  VkMemoryAllocateInfo allocation{};
  allocation.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  allocation.pNext=&dedicated; allocation.allocationSize=requirements.size; allocation.memoryTypeIndex=type;
  if (vkAllocateMemory(context.device,&allocation,nullptr,&result->memory)!=VK_SUCCESS) {
    error="Allocate path tracer image memory failed"; return {};
  }
  if (vkBindImageMemory(context.device,result->image,result->memory,0)!=VK_SUCCESS) {
    error="Bind path tracer image memory failed"; return {};
  }
  result->bytes=requirements.size;
  return result;
}
GrBackendTexture backend_texture(const Image& image, VkImageLayout layout, std::uint32_t family) {
  GrVkImageInfo info;
  info.fImage=image.image; info.fAlloc.fMemory=image.memory; info.fAlloc.fSize=image.bytes;
  info.fImageTiling=VK_IMAGE_TILING_OPTIMAL; info.fImageLayout=layout; info.fFormat=kFormat;
  info.fImageUsageFlags=image.usage; info.fLevelCount=1; info.fCurrentQueueFamily=family;
  return GrBackendTextures::MakeVk(int(image.width),int(image.height),info);
}
int export_memory(VkDevice device, VkDeviceMemory memory) {
#if defined(_WIN32)
  const auto get=reinterpret_cast<PFN_vkGetMemoryWin32HandleKHR>(
      vkGetDeviceProcAddr(device,"vkGetMemoryWin32HandleKHR"));
  VkMemoryGetWin32HandleInfoKHR info{};
  info.sType=VK_STRUCTURE_TYPE_MEMORY_GET_WIN32_HANDLE_INFO_KHR;
  info.memory=memory; info.handleType=kExternalMemoryType;
  HANDLE handle{};
  return get && get(device,&info,&handle)==VK_SUCCESS && handle ? HandleToLong(handle) : -1;
#else
  const auto get=reinterpret_cast<PFN_vkGetMemoryFdKHR>(vkGetDeviceProcAddr(device,"vkGetMemoryFdKHR"));
  VkMemoryGetFdInfoKHR info{};
  info.sType=VK_STRUCTURE_TYPE_MEMORY_GET_FD_INFO_KHR;
  info.memory=memory; info.handleType=kExternalMemoryType;
  int fd=-1;
  return get && get(device,&info,&fd)==VK_SUCCESS ? fd : -1;
#endif
}
VkSemaphore create_semaphore(VkDevice device) {
  VkExportSemaphoreCreateInfo export_info{};
  export_info.sType=VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO;
  export_info.handleTypes=kExternalSemaphoreType;
  VkSemaphoreCreateInfo info{};
  info.sType=VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
  info.pNext=&export_info;
  VkSemaphore semaphore{};
  return vkCreateSemaphore(device,&info,nullptr,&semaphore)==VK_SUCCESS ? semaphore : VK_NULL_HANDLE;
}
int export_semaphore(VkDevice device, VkSemaphore semaphore) {
#if defined(_WIN32)
  const auto get=reinterpret_cast<PFN_vkGetSemaphoreWin32HandleKHR>(
      vkGetDeviceProcAddr(device,"vkGetSemaphoreWin32HandleKHR"));
  VkSemaphoreGetWin32HandleInfoKHR info{};
  info.sType=VK_STRUCTURE_TYPE_SEMAPHORE_GET_WIN32_HANDLE_INFO_KHR;
  info.semaphore=semaphore; info.handleType=kExternalSemaphoreType;
  HANDLE handle{};
  return get && get(device,&info,&handle)==VK_SUCCESS && handle ? HandleToLong(handle) : -1;
#else
  const auto get=reinterpret_cast<PFN_vkGetSemaphoreFdKHR>(vkGetDeviceProcAddr(device,"vkGetSemaphoreFdKHR"));
  VkSemaphoreGetFdInfoKHR info{};
  info.sType=VK_STRUCTURE_TYPE_SEMAPHORE_GET_FD_INFO_KHR;
  info.semaphore=semaphore; info.handleType=kExternalSemaphoreType;
  int fd=-1;
  return get && get(device,&info,&fd)==VK_SUCCESS ? fd : -1;
#endif
}
skgpu::MutableTextureState external_state() {
  return skgpu::MutableTextureStates::MakeVulkan(VK_IMAGE_LAYOUT_GENERAL,VK_QUEUE_FAMILY_EXTERNAL);
}
// Owned by Skia's release callback: freed once the artwork draw has finished on the GPU.
struct ArtworkResources final {
  std::unique_ptr<Image> image;
  VkSemaphore ready{};
  ~ArtworkResources() { if (ready) vkDestroySemaphore(image->device,ready,nullptr); }
};
}

std::optional<std::array<unsigned char,16>> shared_device_uuid() {
  std::string error;
  const auto context=shared_canvas_context(error);
  if (!context) return std::nullopt;
  VkPhysicalDeviceIDProperties id{};
  id.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES;
  VkPhysicalDeviceProperties2 properties{};
  properties.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
  properties.pNext=&id;
  vkGetPhysicalDeviceProperties2(context->physical,&properties);
  std::array<unsigned char,16> uuid{};
  std::copy(std::begin(id.deviceUUID),std::end(id.deviceUUID),uuid.begin());
  return uuid;
}
bool external_interop_available() {
  std::string error;
  return interop_context(error)!=nullptr;
}

std::optional<ExportedArtwork> render_exported_artwork(unsigned width, unsigned height,
    const std::function<void(SkCanvas&)>& draw, std::string& error,
    const std::function<std::shared_ptr<void>(std::size_t)>& admission) {
  const auto context=interop_context(error);
  if (!context) return std::nullopt;
  auto resources=std::make_unique<ArtworkResources>();
  resources->image=create_image(*context,width,height,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT|
      VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT,error,admission);
  if (!resources->image) return std::nullopt;
  resources->ready=create_semaphore(context->device);
  if (!resources->ready) { error="Create path tracer semaphore failed"; return std::nullopt; }
  ExportedArtwork result;
  struct HandleGuard final {
    ExportedArtwork& value;
    bool transferred{};
    ~HandleGuard() {
      if (transferred) return;
      if (value.image.memory_fd >= 0) close_descriptor(value.image.memory_fd);
      if (value.ready_fd >= 0) close_descriptor(value.ready_fd);
    }
  } handles{result};
  result.image = {export_memory(context->device, resources->image->memory),
                  std::size_t(resources->image->bytes), true, width, height};
  result.image.allocation = resources->image->reservation;
  result.ready_fd = export_semaphore(context->device, resources->ready);
  if (result.image.memory_fd < 0 || result.ready_fd < 0) {
    error = "Export path tracer artwork failed";
    return std::nullopt;
  }
  const auto texture = backend_texture(*resources->image, VK_IMAGE_LAYOUT_UNDEFINED, context->family);
  const VkSemaphore ready = resources->ready;
  auto surface = SkSurfaces::WrapBackendTexture(
      context->context.get(), texture, kTopLeft_GrSurfaceOrigin, 1,
      kRGBA_F16_SkColorType, nullptr, nullptr,
      [](void* owner) { delete static_cast<ArtworkResources*>(owner); }, resources.release());
  if (!surface) {
    error = "Wrap path tracer artwork failed";
    return std::nullopt;
  }
  surface->getCanvas()->clear(SK_ColorTRANSPARENT);
  draw(*surface->getCanvas());
  auto signal = GrBackendSemaphores::MakeVk(ready);
  GrFlushInfo flush;
  flush.fNumSemaphores = 1;
  flush.fSignalSemaphores = &signal;
  const auto state = external_state();
  if (context->context->flush(surface.get(), flush, &state) != GrSemaphoresSubmitted::kYes ||
      !context->context->submit(GrSyncCpu::kNo)) {
    error = "Submit path tracer artwork failed";
    return std::nullopt;
  }
  handles.transferred = true;
  return result;
}

struct SolidPresentRing::Impl final {
  std::shared_ptr<SharedVulkanContext> context;
  unsigned width{}, height{};
  struct Slot final {
    std::unique_ptr<Image> image;
    GrBackendTexture texture;
    sk_sp<SkImage> sampled;
    VkSemaphore ready{}, released{};
  };
  std::array<Slot,kSlots> slots;
  VkSemaphore retired{}; // Signalled by the retiring submission, so it is never empty.
  // Runs once the GPU no longer uses the ring (or it never submitted anything).
  ~Impl() {
    if (!context) return;
    for (auto& slot:slots) {
      slot.sampled.reset();
      if (slot.ready) vkDestroySemaphore(context->device,slot.ready,nullptr);
      if (slot.released) vkDestroySemaphore(context->device,slot.released,nullptr);
    }
    if (retired) vkDestroySemaphore(context->device,retired,nullptr);
  }
};
SolidPresentRing::SolidPresentRing(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
SolidPresentRing::~SolidPresentRing() { retire({}); }
std::unique_ptr<SolidPresentRing> SolidPresentRing::create(unsigned width, unsigned height, std::string& error,
    const std::function<std::shared_ptr<void>(std::size_t)>& admission) {
  auto impl=std::make_unique<Impl>();
  impl->context=interop_context(error);
  if (!impl->context || !width || !height) return {};
  impl->width=width; impl->height=height;
  auto& context=*impl->context;
  std::array<GrBackendSemaphore,kSlots> released;
  for (unsigned n=0;n<kSlots;++n) {
    auto& slot=impl->slots[n];
    slot.image=create_image(context,width,height,VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|
        VK_IMAGE_USAGE_TRANSFER_DST_BIT,error,admission);
    if (!slot.image) return {};
    slot.ready=create_semaphore(context.device); slot.released=create_semaphore(context.device);
    if (!slot.ready || !slot.released) { error="Create path tracer semaphores failed"; return {}; }
    slot.texture=backend_texture(*slot.image,VK_IMAGE_LAYOUT_UNDEFINED,context.family);
    slot.sampled=SkImages::BorrowTextureFrom(context.context.get(),slot.texture,kTopLeft_GrSurfaceOrigin,
        kRGBA_F16_SkColorType,kPremul_SkAlphaType,nullptr);
    if (!slot.sampled) { error="Wrap path tracer presentation image failed"; return {}; }
    released[n]=GrBackendSemaphores::MakeVk(slot.released);
  }
  // Every allocation succeeded. A state change records a barrier in the shared canvas
  // context, so from here a failure frees the ring through retire(), after the GPU.
  auto* slots=&impl->slots;
  std::unique_ptr<SolidPresentRing> ring(new SolidPresentRing(std::move(impl)));
  for (auto& slot:*slots) {
    // Hand every slot to CUDA in the layout it is shared in; its first write waits.
    if (!context.context->setBackendTextureState(slot.texture,external_state())) {
      error="Share path tracer presentation image failed"; return {};
    }
  }
  GrFlushInfo flush; flush.fNumSemaphores=kSlots; flush.fSignalSemaphores=released.data();
  if (context.context->flush(flush)!=GrSemaphoresSubmitted::kYes || !context.context->submit(GrSyncCpu::kNo)) {
    error="Submit path tracer presentation images failed"; return {};
  }
  return ring;
}
unsigned SolidPresentRing::width() const noexcept { return impl_ ? impl_->width : 0; }
unsigned SolidPresentRing::height() const noexcept { return impl_ ? impl_->height : 0; }
std::optional<SolidPresentRing::ExportedSlot> SolidPresentRing::export_slot(unsigned index) const {
  if (index>=kSlots || !impl_) return std::nullopt;
  const auto& slot=impl_->slots[index];
  const auto device=impl_->context->device;
  ExportedSlot result;
  result.image={export_memory(device,slot.image->memory),std::size_t(slot.image->bytes),true,impl_->width,impl_->height};
  result.image.allocation=slot.image->reservation;
  result.ready_fd=export_semaphore(device,slot.ready);
  result.released_fd=export_semaphore(device,slot.released);
  if (result.image.memory_fd>=0 && result.ready_fd>=0 && result.released_fd>=0) return result;
  for (const int fd:{result.image.memory_fd,result.ready_fd,result.released_fd}) if (fd>=0) close_descriptor(fd);
  return std::nullopt;
}
const sk_sp<SkImage>& SolidPresentRing::image(unsigned slot) const noexcept {
  static const sk_sp<SkImage> none;
  return impl_ ? impl_->slots[std::min(slot,kSlots-1)].sampled : none;
}
bool SolidPresentRing::wait_ready(unsigned slot) {
  if (slot>=kSlots || !impl_) return false;
  const auto wait=GrBackendSemaphores::MakeVk(impl_->slots[slot].ready);
  return impl_->context->context->wait(1,&wait,false);
}
bool SolidPresentRing::release(unsigned index) {
  if (index>=kSlots || !impl_) return false;
  auto& slot=impl_->slots[index];
  auto& context=*impl_->context->context;
  if (!context.setBackendTextureState(slot.texture,external_state())) return false;
  auto signal=GrBackendSemaphores::MakeVk(slot.released);
  GrFlushInfo flush; flush.fNumSemaphores=1; flush.fSignalSemaphores=&signal;
  return context.flush(flush)==GrSemaphoresSubmitted::kYes && context.submit(GrSyncCpu::kNo);
}
void SolidPresentRing::retire(const std::vector<unsigned>& written) noexcept {
  if (!impl_) return;
  auto* impl=impl_.release();
  for (auto& slot:impl->slots) slot.sampled.reset();
  auto& context=*impl->context->context;
  if (context.abandoned()) { delete impl; return; }
  for (const auto slot:written) if (slot<kSlots) {
    const auto wait=GrBackendSemaphores::MakeVk(impl->slots[slot].ready);
    (void)context.wait(1,&wait,false);
  }
  // A fence signal covers every earlier submission on the queue, so the finished
  // callback of this (non-empty) submission frees the ring only after all its users.
  impl->retired=create_semaphore(impl->context->device);
  GrFlushInfo flush;
  auto signal=GrBackendSemaphores::MakeVk(impl->retired);
  if (impl->retired) { flush.fNumSemaphores=1; flush.fSignalSemaphores=&signal; }
  flush.fFinishedProc=[](GrGpuFinishedContext owner) { delete static_cast<Impl*>(owner); };
  flush.fFinishedContext=impl;
  (void)context.flush(flush);
  (void)context.submit(impl->retired ? GrSyncCpu::kNo : GrSyncCpu::kYes); // Wait only if the semaphore failed.
}
}
