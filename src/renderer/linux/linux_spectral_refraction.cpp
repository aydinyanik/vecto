#include "../spectral_refraction_compute.hpp"
#include "../skia_render_caches.hpp"
#include "spectral_vulkan_resources.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/vk/GrVkBackendSurface.h"
#include "include/gpu/ganesh/vk/GrVkTypes.h"
#include <algorithm>
#include <cstring>

namespace vecto::renderer::spectral {
bool compute(SkSurface& output,const sk_sp<SkImage>& input,const Frame& frame) {
  auto* context=GrAsDirectContext(output.recordingContext());
  if(!context || !input) return false;
  const auto gpu=find_vulkan_devices(*context);if(!gpu || !gpu->queue) return false;
  auto& cache=detail::render_caches().get<VulkanCache>();
  if(!cache.initialize(*gpu)) return false;
  GrBackendTexture source;GrSurfaceOrigin origin{};
  if(!SkImages::GetBackendTextureFromImage(input,&source,true,&origin)) return false;
  auto destination=SkSurfaces::GetBackendTexture(&output,SkSurfaces::BackendHandleAccess::kDiscardWrite);
  context->flushAndSubmit();
  GrVkImageInfo from{},to{};
  if(!GrBackendTextures::GetVkImageInfo(source,&from) || !GrBackendTextures::GetVkImageInfo(destination,&to) ||
      from.fFormat!=VK_FORMAT_R16G16B16A16_SFLOAT || to.fFormat!=from.fFormat) return false;
  auto* slot=cache.acquire();if(!slot) return false;
  auto p=frame.parameters;p.tiles[2]=origin==kBottomLeft_GrSurfaceOrigin?1U:0U;
  const auto rays=p.samples[0]*p.samples[1]*p.samples[2];
  const std::array<VkDeviceSize,5> sizes{sizeof(p),std::max<std::size_t>(1,frame.curves.size())*sizeof(Curve),
      frame.nodes.size()*sizeof(Node),frame.lights.size()*sizeof(Light),frame.wavelengths.size()*sizeof(Float4)};
  std::array<VkDeviceSize,5> offsets{};VkDeviceSize bytes=0;
  for(std::size_t i=0;i<sizes.size();++i) {offsets[i]=bytes;bytes+=(sizes[i]+cache.alignment-1)/cache.alignment*cache.alignment;}
  if(!cache.reserve(cache.data,bytes,VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT) ||
      !cache.reserve(cache.segments,VkDeviceSize(rays)*p.samples[3]*sizeof(Segment),VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) ||
      !cache.reserve(cache.tiles,VkDeviceSize(p.tiles[0])*p.tiles[1]*sizeof(Vec2),VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) ||
      !cache.reserve(cache.connections,VkDeviceSize(rays)*sizeof(std::uint32_t),VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)) return false;
  slot->data=cache.data;slot->segments=cache.segments;slot->tiles=cache.tiles;slot->connections=cache.connections;
  std::vector<std::byte> upload_data(static_cast<std::size_t>(bytes));
  auto* upload=upload_data.data();
  const auto copy=[&](std::size_t at,const void* data,std::size_t length) {if(length) std::memcpy(upload+offsets[at],data,length);};
  copy(0,&p,sizeof(p));copy(1,frame.curves.data(),frame.curves.size()*sizeof(Curve));copy(2,frame.nodes.data(),frame.nodes.size()*sizeof(Node));
  copy(3,frame.lights.data(),frame.lights.size()*sizeof(Light));copy(4,frame.wavelengths.data(),frame.wavelengths.size()*sizeof(Float4));
  slot->input=input;slot->output=sk_ref_sp(&output);
  slot->input_view=cache.view(from.fImage,from.fFormat);slot->output_view=cache.view(to.fImage,to.fFormat);
  if(!slot->input_view || !slot->output_view) return false;
  VkFramebufferCreateInfo framebuffer{};framebuffer.sType=VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
  framebuffer.renderPass=cache.render_pass;framebuffer.attachmentCount=1;framebuffer.pAttachments=&slot->output_view;
  framebuffer.width=p.extent[0];framebuffer.height=p.extent[1];framebuffer.layers=1;
  if(vkCreateFramebuffer(gpu->device,&framebuffer,nullptr,&slot->framebuffer)!=VK_SUCCESS) return false;
  std::array<VkDescriptorBufferInfo,9> buffers{{
      {slot->data->handle,offsets[0],sizes[0]}, {slot->data->handle,offsets[1],sizes[1]},
      {slot->data->handle,offsets[2],sizes[2]}, {slot->segments->handle,0,slot->segments->size},
      {slot->data->handle,offsets[3],sizes[3]}, {slot->data->handle,offsets[4],sizes[4]},
      {slot->tiles->handle,0,slot->tiles->size},{},
      {slot->connections->handle,0,slot->connections->size}}};
  VkDescriptorImageInfo image{cache.sampler,slot->input_view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  std::array<VkWriteDescriptorSet,9> writes{};
  for(std::uint32_t i=0;i<writes.size();++i) {
    auto& write=writes[i];write.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet=slot->descriptors;write.dstBinding=i;write.descriptorCount=1;
    write.descriptorType=i==7?VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    if(i==7) write.pImageInfo=&image;else write.pBufferInfo=&buffers[i];
  }
  vkUpdateDescriptorSets(gpu->device,static_cast<std::uint32_t>(writes.size()),writes.data(),0,nullptr);
  VkCommandBufferBeginInfo begin{};begin.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  const auto command=slot->command;
  if(vkBeginCommandBuffer(command,&begin)!=VK_SUCCESS) return false;
  memory_barrier(command);
  image_barrier(command,from.fImage,from.fImageLayout,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  image_barrier(command,to.fImage,to.fImageLayout,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
  // Vulkan copies these small chunks into command storage during recording.
  // There is no host staging ring to wait on while several FX share the queue.
  for(VkDeviceSize offset=0;offset<bytes;offset+=65536)
    vkCmdUpdateBuffer(command,slot->data->handle,offset,std::min<VkDeviceSize>(65536,bytes-offset),upload+offset);
  vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_COMPUTE,cache.trace);
  vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_COMPUTE,cache.layout,0,1,&slot->descriptors,0,nullptr);
  const auto dispatch=[&](std::uint32_t phase,std::uint32_t offset,std::uint32_t count) {
    memory_barrier(command);const std::array<std::uint32_t,4> constants{phase,offset,count,0};
    vkCmdPushConstants(command,cache.layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof(constants),constants.data());
    vkCmdDispatch(command,(count+63)/64,1,1);
  };
  if(p.coverage[1]>0) dispatch(4,0,p.tiles[0]*p.tiles[1]);
  else {
    dispatch(0,0,p.extent[3]);
    for(auto count=p.extent[3]/2;count>0;count/=2) dispatch(1,count,count);
  }
  dispatch(2,0,rays);dispatch(3,0,rays);memory_barrier(command);
  VkClearValue clear{};
  VkRenderPassBeginInfo pass{};pass.sType=VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
  pass.renderPass=cache.render_pass;pass.framebuffer=slot->framebuffer;pass.renderArea.extent={p.extent[0],p.extent[1]};pass.clearValueCount=1;pass.pClearValues=&clear;
  vkCmdBeginRenderPass(command,&pass,VK_SUBPASS_CONTENTS_INLINE);
  vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,cache.beam);
  vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,cache.layout,0,1,&slot->descriptors,0,nullptr);
  VkViewport viewport{0,0,float(p.extent[0]),float(p.extent[1]),0,1};VkRect2D scissor{{0,0},{p.extent[0],p.extent[1]}};
  vkCmdSetViewport(command,0,1,&viewport);vkCmdSetScissor(command,0,1,&scissor);
  vkCmdDraw(command,rays*p.samples[3]*12,1,0,0);vkCmdEndRenderPass(command);
  if(vkEndCommandBuffer(command)!=VK_SUCCESS) return false;
  VkSubmitInfo submit{};submit.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO;submit.commandBufferCount=1;submit.pCommandBuffers=&command;
  if(vkQueueSubmit(gpu->queue,1,&submit,slot->fence)!=VK_SUCCESS) return false;
  slot->pending=true;
  GrBackendTextures::SetVkImageLayout(&source,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  GrBackendTextures::SetVkImageLayout(&destination,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  return true;
}
} // namespace vecto::renderer::spectral
