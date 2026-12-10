#include "spectral_vulkan_resources.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkSurface.h"
#include <algorithm>
#include <bit>
#include <limits>

namespace vecto::renderer::spectral {
Buffer::~Buffer() {
  if(mapped) vkUnmapMemory(device,memory);
  if(handle) vkDestroyBuffer(device,handle,nullptr);
  if(memory) vkFreeMemory(device,memory,nullptr);
}
Slot::Slot() = default;
Slot::~Slot() = default;
void VulkanCache::release_images(Slot& slot) {
  if(slot.framebuffer) vkDestroyFramebuffer(gpu.device,slot.framebuffer,nullptr);
  if(slot.input_view) vkDestroyImageView(gpu.device,slot.input_view,nullptr);
  if(slot.output_view) vkDestroyImageView(gpu.device,slot.output_view,nullptr);
  slot.framebuffer={};slot.input_view={};slot.output_view={};slot.input.reset();slot.output.reset();
  slot.data.reset();slot.segments.reset();slot.tiles.reset();slot.connections.reset();
}
void VulkanCache::destroy(Slot& slot) {
  release_images(slot);
  if(slot.command) vkFreeCommandBuffers(gpu.device,commands,1,&slot.command);
  if(slot.descriptor_pool) vkDestroyDescriptorPool(gpu.device,slot.descriptor_pool,nullptr);
  if(slot.fence) vkDestroyFence(gpu.device,slot.fence,nullptr);
}
VulkanCache::~VulkanCache() {
  for(auto& slot:slots_) {
    if(slot->pending) (void)vkWaitForFences(gpu.device,1,&slot->fence,VK_TRUE,UINT64_MAX);
    destroy(*slot);
  }
  slots_.clear();
  if(trace) vkDestroyPipeline(gpu.device,trace,nullptr);
  if(beam) vkDestroyPipeline(gpu.device,beam,nullptr);
  if(render_pass) vkDestroyRenderPass(gpu.device,render_pass,nullptr);
  if(sampler) vkDestroySampler(gpu.device,sampler,nullptr);
  if(layout) vkDestroyPipelineLayout(gpu.device,layout,nullptr);
  if(descriptors) vkDestroyDescriptorSetLayout(gpu.device,descriptors,nullptr);
  if(commands) vkDestroyCommandPool(gpu.device,commands,nullptr);
}
VkShaderModule VulkanCache::module(Kernel kernel) const {
  const auto code=kernel_spirv(kernel);
  VkShaderModuleCreateInfo info{};info.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
  info.codeSize=code.size_bytes();info.pCode=code.data();VkShaderModule result{};
  if(vkCreateShaderModule(gpu.device,&info,nullptr,&result)!=VK_SUCCESS) return {};
  return result;
}
bool VulkanCache::initialize(VulkanDevices devices) {
  if(beam) return gpu.device==devices.device;
  if(gpu.device) return false;
  VkPhysicalDeviceFeatures features{};vkGetPhysicalDeviceFeatures(devices.physical,&features);
  if(!features.shaderFloat64) return false;
  gpu=devices;
  VkPhysicalDeviceProperties properties{};vkGetPhysicalDeviceProperties(gpu.physical,&properties);
  alignment=std::max<VkDeviceSize>(256,properties.limits.minStorageBufferOffsetAlignment);
  std::array<VkDescriptorSetLayoutBinding,9> bindings{};
  for(std::uint32_t i=0;i<bindings.size();++i) bindings[i]={i,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT|VK_SHADER_STAGE_VERTEX_BIT,nullptr};
  bindings[7]={7,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
  VkDescriptorSetLayoutCreateInfo descriptor{};descriptor.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
  descriptor.bindingCount=static_cast<std::uint32_t>(bindings.size());descriptor.pBindings=bindings.data();
  if(vkCreateDescriptorSetLayout(gpu.device,&descriptor,nullptr,&descriptors)!=VK_SUCCESS) return false;
  VkPushConstantRange constants{VK_SHADER_STAGE_COMPUTE_BIT,0,16};
  VkPipelineLayoutCreateInfo pipeline{};pipeline.sType=VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  pipeline.setLayoutCount=1;pipeline.pSetLayouts=&descriptors;pipeline.pushConstantRangeCount=1;pipeline.pPushConstantRanges=&constants;
  if(vkCreatePipelineLayout(gpu.device,&pipeline,nullptr,&layout)!=VK_SUCCESS) return false;
  VkCommandPoolCreateInfo pool{};pool.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
  pool.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;pool.queueFamilyIndex=gpu.family;
  if(vkCreateCommandPool(gpu.device,&pool,nullptr,&commands)!=VK_SUCCESS) return false;
  VkSamplerCreateInfo sampling{};sampling.sType=VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
  sampling.magFilter=VK_FILTER_LINEAR;sampling.minFilter=VK_FILTER_LINEAR;sampling.mipmapMode=VK_SAMPLER_MIPMAP_MODE_NEAREST;
  sampling.addressModeU=sampling.addressModeV=sampling.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
  sampling.borderColor=VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
  if(vkCreateSampler(gpu.device,&sampling,nullptr,&sampler)!=VK_SUCCESS) return false;
  return pipelines();
}
bool VulkanCache::pipelines() {
  const auto shader=module(Kernel::trace);if(!shader) return false;
  VkComputePipelineCreateInfo info{};info.sType=VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;info.layout=layout;
  info.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  info.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;info.stage.module=shader;info.stage.pName="main";
  const auto result=vkCreateComputePipelines(gpu.device,VK_NULL_HANDLE,1,&info,nullptr,&trace);
  vkDestroyShaderModule(gpu.device,shader,nullptr);
  if(result!=VK_SUCCESS) return false;
  VkFormatProperties format{};vkGetPhysicalDeviceFormatProperties(gpu.physical,VK_FORMAT_R16G16B16A16_SFLOAT,&format);
  if(!(format.optimalTilingFeatures&VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT)) return false;
  VkAttachmentDescription attachment{};attachment.format=VK_FORMAT_R16G16B16A16_SFLOAT;attachment.samples=VK_SAMPLE_COUNT_1_BIT;
  attachment.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;attachment.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
  attachment.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;attachment.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
  attachment.initialLayout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;attachment.finalLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  VkAttachmentReference reference{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
  VkSubpassDescription subpass{};subpass.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;subpass.colorAttachmentCount=1;subpass.pColorAttachments=&reference;
  std::array<VkSubpassDependency,2> dependencies{};
  dependencies[0].srcSubpass=VK_SUBPASS_EXTERNAL;dependencies[0].dstSubpass=0;
  dependencies[0].srcStageMask=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;dependencies[0].dstStageMask=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  dependencies[0].srcAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;dependencies[0].dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  dependencies[1].srcSubpass=0;dependencies[1].dstSubpass=VK_SUBPASS_EXTERNAL;
  dependencies[1].srcStageMask=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;dependencies[1].dstStageMask=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
  dependencies[1].srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;dependencies[1].dstAccessMask=VK_ACCESS_MEMORY_READ_BIT;
  VkRenderPassCreateInfo pass{};pass.sType=VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
  pass.attachmentCount=1;pass.pAttachments=&attachment;pass.subpassCount=1;pass.pSubpasses=&subpass;
  pass.dependencyCount=static_cast<std::uint32_t>(dependencies.size());pass.pDependencies=dependencies.data();
  if(vkCreateRenderPass(gpu.device,&pass,nullptr,&render_pass)!=VK_SUCCESS) return false;
  return graphics_pipeline();
}
bool VulkanCache::graphics_pipeline() {
  const auto vertex=module(Kernel::vertex),fragment=module(Kernel::fragment);
  if(!vertex || !fragment) {
    if(vertex) vkDestroyShaderModule(gpu.device,vertex,nullptr);
    if(fragment) vkDestroyShaderModule(gpu.device,fragment,nullptr);
    return false;
  }
  std::array<VkPipelineShaderStageCreateInfo,2> stages{};
  for(auto& stage:stages) {stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;stage.pName="main";}
  stages[0].stage=VK_SHADER_STAGE_VERTEX_BIT;stages[0].module=vertex;
  stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT;stages[1].module=fragment;
  VkPipelineVertexInputStateCreateInfo vertices{};vertices.sType=VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
  VkPipelineInputAssemblyStateCreateInfo assembly{};assembly.sType=VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;assembly.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkPipelineViewportStateCreateInfo viewport{};viewport.sType=VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;viewport.viewportCount=1;viewport.scissorCount=1;
  VkPipelineRasterizationStateCreateInfo raster{};raster.sType=VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
  raster.polygonMode=VK_POLYGON_MODE_FILL;raster.cullMode=VK_CULL_MODE_NONE;raster.lineWidth=1;
  VkPipelineMultisampleStateCreateInfo multisample{};multisample.sType=VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;multisample.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
  VkPipelineColorBlendAttachmentState blend{};blend.blendEnable=VK_TRUE;
  blend.srcColorBlendFactor=blend.dstColorBlendFactor=blend.srcAlphaBlendFactor=blend.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE;
  blend.colorBlendOp=VK_BLEND_OP_ADD;blend.alphaBlendOp=VK_BLEND_OP_MAX;blend.colorWriteMask=0xf;
  VkPipelineColorBlendStateCreateInfo blending{};blending.sType=VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;blending.attachmentCount=1;blending.pAttachments=&blend;
  const std::array<VkDynamicState,2> dynamic_states{VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dynamic{};dynamic.sType=VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
  dynamic.dynamicStateCount=static_cast<std::uint32_t>(dynamic_states.size());dynamic.pDynamicStates=dynamic_states.data();
  VkGraphicsPipelineCreateInfo info{};info.sType=VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
  info.stageCount=static_cast<std::uint32_t>(stages.size());info.pStages=stages.data();info.pVertexInputState=&vertices;info.pInputAssemblyState=&assembly;
  info.pViewportState=&viewport;info.pRasterizationState=&raster;info.pMultisampleState=&multisample;info.pColorBlendState=&blending;
  info.pDynamicState=&dynamic;info.layout=layout;info.renderPass=render_pass;
  const auto result=vkCreateGraphicsPipelines(gpu.device,VK_NULL_HANDLE,1,&info,nullptr,&beam);
  vkDestroyShaderModule(gpu.device,vertex,nullptr);vkDestroyShaderModule(gpu.device,fragment,nullptr);
  return result==VK_SUCCESS;
}
Slot* VulkanCache::acquire() {
  Slot* available=nullptr;
  for(auto& slot:slots_) {
    if(slot->pending && vkGetFenceStatus(gpu.device,slot->fence)!=VK_SUCCESS) continue;
    slot->pending=false;release_images(*slot);
    if(!available) available=slot.get();
  }
  if(available) {
    if(vkResetFences(gpu.device,1,&available->fence)!=VK_SUCCESS || vkResetCommandBuffer(available->command,0)!=VK_SUCCESS) return nullptr;
    return available;
  }
  // Bound outstanding work and retained GPU resources without waiting on input.
  if(slots_.size()>=64) return nullptr;
  slots_.reserve(slots_.size() + 1);
  auto slot=std::make_unique<Slot>();
  VkCommandBufferAllocateInfo commands_info{};commands_info.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
  commands_info.commandPool=commands;commands_info.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;commands_info.commandBufferCount=1;
  if(vkAllocateCommandBuffers(gpu.device,&commands_info,&slot->command)!=VK_SUCCESS) return nullptr;
  const auto fail=[&]()->Slot*{destroy(*slot);return nullptr;};
  std::array<VkDescriptorPoolSize,2> sizes{{{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,8},{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1}}};
  VkDescriptorPoolCreateInfo pool{};pool.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  pool.maxSets=1;pool.poolSizeCount=static_cast<std::uint32_t>(sizes.size());pool.pPoolSizes=sizes.data();
  if(vkCreateDescriptorPool(gpu.device,&pool,nullptr,&slot->descriptor_pool)!=VK_SUCCESS) return fail();
  VkDescriptorSetAllocateInfo set{};set.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
  set.descriptorPool=slot->descriptor_pool;set.descriptorSetCount=1;set.pSetLayouts=&descriptors;
  if(vkAllocateDescriptorSets(gpu.device,&set,&slot->descriptors)!=VK_SUCCESS) return fail();
  VkFenceCreateInfo fence{};fence.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
  if(vkCreateFence(gpu.device,&fence,nullptr,&slot->fence)!=VK_SUCCESS) return fail();
  slots_.push_back(std::move(slot));return slots_.back().get();
}
bool VulkanCache::reserve(std::shared_ptr<Buffer>& buffer,VkDeviceSize bytes,VkBufferUsageFlags usage) {
  if(buffer && buffer->size>=bytes) return true;
  auto next=std::make_shared<Buffer>();next->device=gpu.device;next->size=std::bit_ceil(std::max<VkDeviceSize>(bytes,256));
  if(next->size>128ULL*1024*1024) return false;
  VkBufferCreateInfo info{};info.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;info.size=next->size;info.usage=usage;info.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
  if(vkCreateBuffer(gpu.device,&info,nullptr,&next->handle)!=VK_SUCCESS) return false;
  VkMemoryRequirements requirements{};vkGetBufferMemoryRequirements(gpu.device,next->handle,&requirements);
  VkPhysicalDeviceMemoryProperties properties{};vkGetPhysicalDeviceMemoryProperties(gpu.physical,&properties);
  const VkMemoryPropertyFlags flags=VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
  std::uint32_t type=properties.memoryTypeCount;
  for(std::uint32_t i=0;i<properties.memoryTypeCount;++i)
    if((requirements.memoryTypeBits&(1U<<i)) && (properties.memoryTypes[i].propertyFlags&flags)==flags) {type=i;break;}
  if(type==properties.memoryTypeCount) return false;
  VkMemoryAllocateInfo allocation{};allocation.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;allocation.allocationSize=requirements.size;allocation.memoryTypeIndex=type;
  if(vkAllocateMemory(gpu.device,&allocation,nullptr,&next->memory)!=VK_SUCCESS || vkBindBufferMemory(gpu.device,next->handle,next->memory,0)!=VK_SUCCESS) return false;
  buffer=std::move(next);return true;
}
VkImageView VulkanCache::view(VkImage image,VkFormat format) const {
  VkImageViewCreateInfo info{};info.sType=VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
  info.image=image;info.viewType=VK_IMAGE_VIEW_TYPE_2D;info.format=format;info.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
  VkImageView result{};if(vkCreateImageView(gpu.device,&info,nullptr,&result)!=VK_SUCCESS) return {};
  return result;
}
void memory_barrier(VkCommandBuffer command) {
  VkMemoryBarrier barrier{};barrier.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER;
  barrier.srcAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
  vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,1,&barrier,0,nullptr,0,nullptr);
}
void image_barrier(VkCommandBuffer command,VkImage image,VkImageLayout before,VkImageLayout after) {
  VkImageMemoryBarrier barrier{};barrier.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
  barrier.oldLayout=before;barrier.newLayout=after;barrier.image=image;
  barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
  barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
  barrier.srcAccessMask=before==VK_IMAGE_LAYOUT_UNDEFINED?0:VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
  barrier.dstAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
  vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,1,&barrier);
}
} // namespace vecto::renderer::spectral
