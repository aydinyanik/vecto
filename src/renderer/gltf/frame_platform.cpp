#include "vecto/platform/environment.hpp"
#include "frame_platform.hpp"
#include "artwork_import.hpp"
#include "external_import.hpp"
#include "solid/render/external_artwork.hpp"
#include <filament/SwapChain.h>
#include <filament/Engine.h>
#include <algorithm>
#include <cstring>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>
namespace vecto::renderer::gltf {
using namespace bluevk;
FramePlatform::FramePlatform(VkExtent2D size,std::shared_ptr<CanvasBridge> bridge,std::function<std::shared_ptr<void>(VkDeviceSize)> reserve)
 :extent_(size),bridge_(std::move(bridge)),reserve_(std::move(reserve)) {}
FramePlatform::ExternalImageHandle FramePlatform::prepare_artwork(filament::Engine& engine,std::shared_ptr<const solid::ExternalArtwork> source,bool allow_signed) {
  ExternalImageHandle handle(new ArtworkImage(std::move(source)));
  static_cast<ArtworkImage&>(*handle).allow_signed=allow_signed;
  // This is the layer worker, never the UI. Quiesce the driver before borrowing
  // its queue, and surface allocation/import failures through the worker error path.
  engine.flushAndWait();
  (void)import_artwork(*this,static_cast<const ArtworkImage&>(*handle),reserve_);
  return handle;
}
FramePlatform::ExternalImageMetadata FramePlatform::extractExternalImageMetadata(ExternalImageHandleRef image) const {
  const auto& source=*static_cast<const ArtworkImage&>(*image).source;ExternalImageMetadata result{};
  result.filamentFormat=filament::backend::TextureFormat::RGBA16F;result.filamentUsage=filament::backend::TextureUsage::SAMPLEABLE;
  result.width=source.width;result.height=source.height;result.layers=1;result.samples=VK_SAMPLE_COUNT_1_BIT;result.format=VK_FORMAT_R16G16B16A16_SFLOAT;
  result.usage=VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;return result;
}
FramePlatform::ImageData FramePlatform::createVkImageFromExternal(ExternalImageHandleRef image,uint32_t width,uint32_t height) const {
  const auto& artwork=static_cast<const ArtworkImage&>(*image);require(width==artwork.source->width && height==artwork.source->height,"Artwork import dimensions differ");
  ImageData result;result.internal.image=artwork.copy.image;result.internal.initialLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;return result;
}
FramePlatform::Customization FramePlatform::getCustomization() const noexcept {
  Customization result;result.isSRGBSwapChainSupported=false;result.transitionSwapChainImageLayoutForPresent=false;
  result.flushAndWaitOnWindowResize=true;return result;
}
VkDevice FramePlatform::createVkDevice(VkDeviceCreateInfo const& info) noexcept {
  try {
    std::vector<const char*> extensions(info.ppEnabledExtensionNames,info.ppEnabledExtensionNames+info.enabledExtensionCount);
    const auto has=[&](const char* name){return std::any_of(extensions.begin(),extensions.end(),[&](const char* value){return std::strcmp(value,name)==0;});};
    if(has(VK_KHR_DEPTH_STENCIL_RESOLVE_EXTENSION_NAME) && !has(VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME))extensions.push_back(VK_KHR_CREATE_RENDERPASS_2_EXTENSION_NAME);
    if(bridge_)add_external_import_extensions(extensions);
    auto adjusted=info;adjusted.enabledExtensionCount=uint32_t(extensions.size());adjusted.ppEnabledExtensionNames=extensions.data();
    return filament::backend::VulkanPlatform::createVkDevice(adjusted);
  } catch(...) {return VK_NULL_HANDLE;}
}
FramePlatform::SwapChainPtr FramePlatform::createSwapChain(void*,uint64_t flags,VkExtent2D) {
  const std::lock_guard lock(mutex_);
  require(ring_ && (flags&filament::SwapChain::CONFIG_TRANSPARENT),"Invalid glTF target generation");
  return &handle_;
}
void FramePlatform::rebind(VkExtent2D extent,std::shared_ptr<CanvasBridge> bridge) {
  const std::lock_guard lock(mutex_);require(ring_ && !replacement_,"Invalid glTF resize admission");
  replacement_extent_=extent;replacement_bridge_=std::move(bridge);
  replacement_=allocate(extent,replacement_bridge_);
}
bool FramePlatform::hasResized(SwapChainPtr handle) {
  const std::lock_guard lock(mutex_);require(handle==&handle_,"Unknown glTF target");return bool(replacement_);
}
VkResult FramePlatform::recreate(SwapChainPtr handle) {
  const std::lock_guard lock(mutex_);require(handle==&handle_ && replacement_,"Invalid glTF resize");
  release_ring();ring_=std::move(replacement_);bridge_=std::move(replacement_bridge_);extent_=replacement_extent_;next_=0;
  return VK_SUCCESS;
}
void FramePlatform::prepare() {
  const std::lock_guard lock(mutex_);require(!ring_,"glTF target already prepared");ring_=allocate(extent_,bridge_);
}
std::unique_ptr<FramePlatform::Ring> FramePlatform::allocate(VkExtent2D extent,const std::shared_ptr<CanvasBridge>& bridge) {
  require(extent.width && extent.height && extent.width<=8192 && extent.height<=8192,"glTF target extent exceeds limit");
  auto result=std::make_unique<Ring>();auto& r=*result;const auto device=getDevice();
  try {
  VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};pool.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;pool.queueFamilyIndex=getGraphicsQueueFamilyIndex();
  checked(vkCreateCommandPool(device,&pool,nullptr,&r.pool),"Create glTF copy pool");
  for(auto& slot:r.slots) {
    slot.color=make_image(getPhysicalDevice(),device,extent,VK_FORMAT_R16G16B16A16_SFLOAT,VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_SAMPLED_BIT,reserve_);
    VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};checked(vkCreateSemaphore(device,&semaphore,nullptr,&slot.returned),"Create glTF return semaphore");
    VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};fence.flags=VK_FENCE_CREATE_SIGNALED_BIT;
    checked(vkCreateFence(device,&fence,nullptr,&slot.fence),"Create glTF copy fence");
    VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};allocate.commandPool=r.pool;allocate.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;allocate.commandBufferCount=1;
    checked(vkAllocateCommandBuffers(device,&allocate,&slot.commands),"Allocate glTF copy commands");
  }
  r.depth=make_image(getPhysicalDevice(),device,extent,VK_FORMAT_D32_SFLOAT,VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,reserve_);
  if(bridge)bridge->import(getPhysicalDevice(),device,getGraphicsQueueFamilyIndex());
  return result;
  }catch(...){
    if(bridge && !bridge->imports_destroyed())bridge->destroy_imports();
    for(auto& slot:r.slots){vkDestroySemaphore(device,slot.returned,nullptr);vkDestroyFence(device,slot.fence,nullptr);destroy_image(device,slot.color);}
    destroy_image(device,r.depth);vkDestroyCommandPool(device,r.pool,nullptr);throw;
  }
}
void FramePlatform::release_prepared() {if(ring_)destroy(&handle_);}
FramePlatform::SwapChainBundle FramePlatform::getSwapChainBundle(SwapChainPtr handle) {
  require(handle==&handle_,"Unknown glTF swapchain");SwapChainBundle result;
  result.colors=utils::FixedCapacityVector<VkImage>::with_capacity(3);
  for(const auto& slot:ring_->slots)result.colors.push_back(slot.color.image);
  result.depth=ring_->depth.image;result.colorFormat=VK_FORMAT_R16G16B16A16_SFLOAT;result.depthFormat=VK_FORMAT_D32_SFLOAT;result.extent=extent_;return result;
}
bool FramePlatform::can_render() {
  const std::lock_guard lock(mutex_);if(!ring_)return false;
  for(unsigned i=0;i<3;++i) {
    const auto& slot=ring_->slots[i];
    if(!slot.acquired && (!bridge_ || !bridge_->pending(i)) && (!slot.in_flight || vkGetFenceStatus(getDevice(),slot.fence)==VK_SUCCESS))return true;
  }
  return false;
}
VkResult FramePlatform::acquire(SwapChainPtr handle,ImageSyncData* data) {
  const std::lock_guard lock(mutex_);require(handle==&handle_,"Unknown glTF swapchain");
  for(unsigned offset=0;offset<3;++offset) {
    const auto i=(next_+offset)%3;auto& slot=ring_->slots[i];
    if(slot.acquired || (bridge_ && bridge_->pending(i)))continue;
    if(slot.in_flight) {
      const auto status=vkGetFenceStatus(getDevice(),slot.fence);if(status==VK_NOT_READY)continue;
      checked(status,"Poll glTF copy fence");slot.in_flight=false;
    }
    checked(vkResetFences(getDevice(),1,&slot.fence),"Reset glTF copy fence");
    data->imageIndex=i;data->imageReadySemaphore=slot.has_return?slot.returned:VK_NULL_HANDLE;
    slot.acquired=true;next_=(i+1)%3;return VK_SUCCESS;
  }
  return VK_NOT_READY;
}
VkResult FramePlatform::present(SwapChainPtr handle,uint32_t index,VkSemaphore finished) {
  const std::lock_guard lock(mutex_);require(handle==&handle_ && index<3 && finished,"Invalid glTF presentation");
  auto& slot=ring_->slots[index];require(slot.acquired && !slot.in_flight,"glTF slot ownership mismatch");
  checked(vkResetCommandBuffer(slot.commands,0),"Reset glTF copy commands");
  VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  checked(vkBeginCommandBuffer(slot.commands,&begin),"Begin glTF copy");
  if(bridge_) {
    barrier(slot.commands,slot.color.image,VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT);
    bridge_->record(slot.commands,slot.color.image,index);
    barrier(slot.commands,slot.color.image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL,VK_ACCESS_TRANSFER_READ_BIT,VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
  }
  checked(vkEndCommandBuffer(slot.commands),"End glTF copy");
  const std::array<VkSemaphore,2> waits{finished,bridge_?bridge_->released(index):VK_NULL_HANDLE};
  const std::array<VkSemaphore,2> signals{slot.returned,bridge_?bridge_->ready(index):VK_NULL_HANDLE};
  const std::array<VkPipelineStageFlags,2> stages{VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT};
  VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.waitSemaphoreCount=bridge_?2:1;submit.pWaitSemaphores=waits.data();submit.pWaitDstStageMask=stages.data();
  submit.commandBufferCount=1;submit.pCommandBuffers=&slot.commands;submit.signalSemaphoreCount=bridge_?2:1;submit.pSignalSemaphores=signals.data();
  checked(vkQueueSubmit(getGraphicsQueue(),1,&submit,slot.fence),"Submit glTF frame copy");
  if(vecto::platform::environment_set("VECTO_FILAMENT_LATENCY_TRACE"))std::fprintf(stderr,"Filament latency stage=export request=%llu at_us=%lld\n",static_cast<unsigned long long>(submitted_.load()),static_cast<long long>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()));
  if(bridge_)bridge_->publish(index,submitted_.load()!=requested_.load(),submitted_);
  slot.acquired=false;slot.in_flight=true;slot.has_return=true;++completed_;return VK_SUCCESS;
}
bool FramePlatform::pending() const {if(bridge_)for(unsigned i=0;i<3;++i)if(bridge_->pending(i))return true;return false;}
void FramePlatform::destroy(SwapChainPtr handle) {
  const std::lock_guard lock(mutex_);require(handle==&handle_,"Unknown glTF swapchain retirement");
  release_ring();
  if(replacement_){ring_=std::move(replacement_);bridge_=std::move(replacement_bridge_);release_ring();}
}
void FramePlatform::release_ring() {
  const auto device=getDevice();for(auto& slot:ring_->slots)if(slot.in_flight)wait_fence(device,slot.fence);
  if(bridge_) {if(pending())bridge_->defer_to_retirement();bridge_->destroy_imports();}
  for(auto& slot:ring_->slots) {vkDestroySemaphore(device,slot.returned,nullptr);vkDestroyFence(device,slot.fence,nullptr);destroy_image(device,slot.color);}
  destroy_image(device,ring_->depth);vkDestroyCommandPool(device,ring_->pool,nullptr);ring_.reset();
}
}
