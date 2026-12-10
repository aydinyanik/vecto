#include "artwork_import.hpp"
#include "external_import.hpp"
#include "frame_platform.hpp"
#include <filament/Texture.h>
#include "solid/render/external_artwork.hpp"
#include <cstring>
namespace vecto::renderer::gltf {
filament::Texture* import_raw_field(FramePlatform& platform,filament::Engine& engine,std::shared_ptr<const solid::ExternalArtwork> source) {
  require(source && source->raw_data,"Field import requires raw data");
  auto imported=platform.prepare_artwork(engine,source);
  auto* texture=filament::Texture::Builder().width(source->width).height(source->height).levels(1)
      .sampler(filament::Texture::Sampler::SAMPLER_2D).format(filament::Texture::InternalFormat::RGBA16F)
      .usage(filament::Texture::Usage::SAMPLEABLE).external().build(engine);
  require(texture,"Field texture allocation failed");texture->setExternalImage(engine,imported);return texture;
}
filament::Texture* import_artwork_texture(FramePlatform& platform,filament::Engine& engine,
    std::shared_ptr<const solid::ExternalArtwork> source,unsigned width,unsigned height) {
  auto imported=platform.prepare_artwork(engine,std::move(source));
  auto* texture=filament::Texture::Builder().width(width).height(height).levels(1)
      .sampler(filament::Texture::Sampler::SAMPLER_2D).format(filament::Texture::InternalFormat::RGBA16F)
      .usage(filament::Texture::Usage::SAMPLEABLE).external().build(engine);
  require(texture,"Filament artwork texture allocation failed");
  texture->setExternalImage(engine,imported);
  return texture;
}
using namespace bluevk;
ArtworkImage::ArtworkImage(std::shared_ptr<const solid::ExternalArtwork> s):source(std::move(s)){}
ArtworkImage::~ArtworkImage(){if(device)destroy_image(device,copy);}
namespace {
struct Temporary final {
  VkDevice device{};Image imported;VkCommandPool pool{};VkFence fence{};VkSemaphore ready{};bool submitted{};
  ~Temporary(){if(submitted)vkWaitForFences(device,1,&fence,VK_TRUE,UINT64_MAX);if(fence)vkDestroyFence(device,fence,nullptr);if(pool)vkDestroyCommandPool(device,pool,nullptr);if(ready)vkDestroySemaphore(device,ready,nullptr);destroy_image(device,imported);}
};
void ownership(VkCommandBuffer command,VkImage image,uint32_t family,bool acquire){
  VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};b.srcAccessMask=acquire?0:VK_ACCESS_TRANSFER_READ_BIT;b.dstAccessMask=acquire?VK_ACCESS_TRANSFER_READ_BIT:0;
  b.oldLayout=b.newLayout=VK_IMAGE_LAYOUT_GENERAL;b.srcQueueFamilyIndex=acquire?VK_QUEUE_FAMILY_EXTERNAL:family;b.dstQueueFamilyIndex=acquire?family:VK_QUEUE_FAMILY_EXTERNAL;
  b.image=image;b.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
  vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,1,&b);
}
}
filament::backend::VulkanPlatform::ImageData import_artwork(const filament::backend::VulkanPlatform& platform,const ArtworkImage& handle,
    const std::function<std::shared_ptr<void>(VkDeviceSize)>& reserve){
  const auto& source=*handle.source;const auto device=platform.getDevice();const auto physical=platform.getPhysicalDevice();
  require((!source.signed_prefix || handle.allow_signed) && source.width && source.height,"Filament artwork import requires an explicitly admitted signed prefix");
  VkPhysicalDeviceIDProperties identity{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};properties.pNext=&identity;vkGetPhysicalDeviceProperties2(physical,&properties);
  require(std::memcmp(identity.deviceUUID,source.device_uuid.data(),VK_UUID_SIZE)==0,"Artwork and Filament GPU devices differ");
  if(!handle.copy.image){
    const std::lock_guard lock(source.import_mutex);
    Temporary temp;temp.device=device;
    VkExternalMemoryImageCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};external.handleTypes=external_memory_type;
    VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};info.pNext=&external;info.imageType=VK_IMAGE_TYPE_2D;info.format=VK_FORMAT_R16G16B16A16_SFLOAT;
    info.extent={source.width,source.height,1};info.mipLevels=1;info.arrayLayers=1;info.samples=VK_SAMPLE_COUNT_1_BIT;info.tiling=VK_IMAGE_TILING_OPTIMAL;
    info.usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT|VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT;info.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
    checked(vkCreateImage(device,&info,nullptr,&temp.imported.image),"create artwork import");
    VkMemoryRequirements requirements{};vkGetImageMemoryRequirements(device,temp.imported.image,&requirements);require(requirements.size==source.bytes,"Artwork import allocation mismatch");
    VkPhysicalDeviceMemoryProperties memory{};vkGetPhysicalDeviceMemoryProperties(physical,&memory);uint32_t type=UINT32_MAX;
    for(uint32_t i=0;i<memory.memoryTypeCount;++i)if((requirements.memoryTypeBits&(1u<<i)) && (memory.memoryTypes[i].propertyFlags&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)){type=i;break;}
    require(type!=UINT32_MAX,"Artwork compatible device memory unavailable");
    VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};dedicated.image=temp.imported.image;
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};allocation.pNext=source.dedicated?&dedicated:nullptr;allocation.allocationSize=source.bytes;allocation.memoryTypeIndex=type;
    // The source keeps its own handle; the import takes over a duplicate.
    const int memory_handle=duplicate_external(source.memory_fd,"Artwork memory handle unavailable");
    checked(import_external_memory(device,allocation,memory_handle,temp.imported.memory),"import artwork memory");
    checked(vkBindImageMemory(device,temp.imported.image,temp.imported.memory,0),"bind artwork import");
    handle.device=device;handle.copy=make_image(physical,device,{source.width,source.height},VK_FORMAT_R16G16B16A16_SFLOAT,VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT,reserve);
    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};pool.queueFamilyIndex=platform.getGraphicsQueueFamilyIndex();checked(vkCreateCommandPool(device,&pool,nullptr,&temp.pool),"create artwork command pool");
    VkCommandBufferAllocateInfo commands{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};commands.commandPool=temp.pool;commands.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;commands.commandBufferCount=1;VkCommandBuffer command{};checked(vkAllocateCommandBuffers(device,&commands,&command),"allocate artwork commands");
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;checked(vkBeginCommandBuffer(command,&begin),"begin artwork copy");
    ownership(command,temp.imported.image,pool.queueFamilyIndex,true);
    barrier(command,handle.copy.image,VK_IMAGE_LAYOUT_UNDEFINED,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,0,VK_ACCESS_TRANSFER_WRITE_BIT);
    VkImageCopy region{};region.srcSubresource=region.dstSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};region.extent={source.width,source.height,1};
    vkCmdCopyImage(command,temp.imported.image,VK_IMAGE_LAYOUT_GENERAL,handle.copy.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&region);
    ownership(command,temp.imported.image,pool.queueFamilyIndex,false);
    barrier(command,handle.copy.image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT);
    checked(vkEndCommandBuffer(command),"end artwork copy");
    VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};checked(vkCreateFence(device,&fence,nullptr,&temp.fence),"create artwork fence");
    // A source is immutable. Renderer switches may copy again, but its binary ready signal is consumed once.
    const bool wait=!source.waited.load();
    if(wait){VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};checked(vkCreateSemaphore(device,&semaphore,nullptr,&temp.ready),"create artwork semaphore");
      const int ready_handle=duplicate_external(source.ready_fd,"Artwork ready handle unavailable");
      checked(import_external_semaphore(device,temp.ready,ready_handle),"import artwork ready");}
    VkPipelineStageFlags stage=VK_PIPELINE_STAGE_TRANSFER_BIT;VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&command;if(wait){submit.waitSemaphoreCount=1;submit.pWaitSemaphores=&temp.ready;submit.pWaitDstStageMask=&stage;}
    checked(vkQueueSubmit(platform.getGraphicsQueue(),1,&submit,temp.fence),"submit artwork copy");temp.submitted=true;wait_fence(device,temp.fence);if(wait)source.waited.store(true);
  }
  // A null memory handle keeps VulkanTextureState from freeing the copy; its retained
  // ExternalImageHandle owns both image and memory until all texture views retire.
  filament::backend::VulkanPlatform::ImageData result;result.internal.image=handle.copy.image;result.internal.initialLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;return result;
}
}
