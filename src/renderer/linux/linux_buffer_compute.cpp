#include "../buffer_compute.hpp"
#include "../skia_render_caches.hpp"
#include "linux_vulkan_devices.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/vk/GrVkBackendSurface.h"
#include "include/gpu/ganesh/vk/GrVkTypes.h"
#include <algorithm>
#include <bit>
#include <memory>
#include <mutex>
#include <vector>

namespace vecto::renderer::detail {
namespace {
struct Buffer {
  VkDevice device{}; VkBuffer buffer{}; VkDeviceMemory memory{}; VkDeviceSize size{};
  ~Buffer() { if (buffer) vkDestroyBuffer(device,buffer,nullptr); if (memory) vkFreeMemory(device,memory,nullptr); }
};
struct Job {
  VkFence fence{}; VkCommandBuffer command{}; VkDescriptorPool descriptors{};
  std::shared_ptr<Buffer> buffer;
  sk_sp<SkImage> input;
  std::vector<sk_sp<SkImage>> inputs;
  std::shared_ptr<BufferComputeStore> store;
  sk_sp<SkSurface> output;
};
// A device-local storage buffer usable for transfers and indirect dispatch.
std::shared_ptr<Buffer> allocate_buffer(const VulkanDevices& gpu, VkDeviceSize bytes) {
  VkPhysicalDeviceProperties properties{}; vkGetPhysicalDeviceProperties(gpu.physical,&properties);
  auto next=std::make_shared<Buffer>(); next->device=gpu.device; next->size=bytes;
  if (bytes==0 || bytes>properties.limits.maxStorageBufferRange) return nullptr;
  VkBufferCreateInfo info{}; info.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO; info.size=next->size;
  info.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT|
      VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
  info.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
  if (vkCreateBuffer(gpu.device,&info,nullptr,&next->buffer)!=VK_SUCCESS) return nullptr;
  VkMemoryRequirements requirements{}; vkGetBufferMemoryRequirements(gpu.device,next->buffer,&requirements);
  VkPhysicalDeviceMemoryProperties memory{}; vkGetPhysicalDeviceMemoryProperties(gpu.physical,&memory);
  for (std::uint32_t i=0;i<memory.memoryTypeCount;++i) {
    if (!(requirements.memoryTypeBits&(1U<<i)) || !(memory.memoryTypes[i].propertyFlags&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) continue;
    VkMemoryAllocateInfo allocation{}; allocation.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocation.allocationSize=requirements.size; allocation.memoryTypeIndex=i;
    if (vkAllocateMemory(gpu.device,&allocation,nullptr,&next->memory)!=VK_SUCCESS) return nullptr;
    if (vkBindBufferMemory(gpu.device,next->buffer,next->memory,0)!=VK_SUCCESS) return nullptr;
    return next;
  }
  return nullptr;
}
class VulkanBufferComputeStore final : public BufferComputeStore {
 public:
  explicit VulkanBufferComputeStore(std::shared_ptr<Buffer> buffer) : buffer_(std::move(buffer)) {}
  [[nodiscard]] std::uint64_t bytes() const noexcept override { return buffer_->size; }
  [[nodiscard]] const Buffer& buffer() const noexcept { return *buffer_; }
 private:
  std::shared_ptr<Buffer> buffer_;
};
struct Pipeline { const BufferComputeProgram* program{}; VkPipelineLayout layout{}; VkPipeline pipeline{}; };
struct ComputeCache {
  VulkanDevices gpu{};
  VkDescriptorSetLayout descriptors{}; VkCommandPool commands{};
  std::vector<Pipeline> pipelines;
  std::shared_ptr<Buffer> buffer;
  std::vector<Job> jobs;
  void destroy(Job& job) {
    if (job.command) vkFreeCommandBuffers(gpu.device,commands,1,&job.command);
    if (job.descriptors) vkDestroyDescriptorPool(gpu.device,job.descriptors,nullptr);
    if (job.fence) vkDestroyFence(gpu.device,job.fence,nullptr);
  }
  ~ComputeCache() {
    for (auto& job:jobs) {
      (void)vkWaitForFences(gpu.device,1,&job.fence,VK_TRUE,UINT64_MAX);
      destroy(job);
    }
    for (const auto& entry:pipelines) {
      if (entry.pipeline) vkDestroyPipeline(gpu.device,entry.pipeline,nullptr);
      if (entry.layout) vkDestroyPipelineLayout(gpu.device,entry.layout,nullptr);
    }
    if (descriptors) vkDestroyDescriptorSetLayout(gpu.device,descriptors,nullptr);
    if (commands) vkDestroyCommandPool(gpu.device,commands,nullptr);
  }
  // A job is still on the GPU.
  [[nodiscard]] bool busy() const {
    return std::ranges::any_of(jobs, [&](const Job& job) {
      return vkGetFenceStatus(gpu.device, job.fence) != VK_SUCCESS;
    });
  }
  bool initialize(VulkanDevices devices) {
    if (commands) return gpu.device==devices.device;
    if (gpu.device) return false;
    gpu=devices;
    // Binding 0 is the job buffer; binding 1 a persistent store (the job buffer when none).
    const VkDescriptorSetLayoutBinding bindings[2]{{0,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr},
        {1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr}};
    VkDescriptorSetLayoutCreateInfo descriptor{}; descriptor.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    descriptor.bindingCount=2; descriptor.pBindings=bindings;
    if (vkCreateDescriptorSetLayout(gpu.device,&descriptor,nullptr,&descriptors)!=VK_SUCCESS) return false;
    VkCommandPoolCreateInfo pool{}; pool.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pool.flags=VK_COMMAND_POOL_CREATE_TRANSIENT_BIT; pool.queueFamilyIndex=gpu.family;
    return vkCreateCommandPool(gpu.device,&pool,nullptr,&commands)==VK_SUCCESS;
  }
  const Pipeline* pipeline(const BufferComputeProgram& program) {
    for (const auto& entry:pipelines) if (entry.program==&program) return entry.pipeline ? &entry : nullptr;
    auto& entry=pipelines.emplace_back(Pipeline{&program});
    VkPushConstantRange constants{VK_SHADER_STAGE_COMPUTE_BIT,0,program.constant_words*4};
    VkPipelineLayoutCreateInfo info{}; info.sType=VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    info.setLayoutCount=1; info.pSetLayouts=&descriptors; info.pushConstantRangeCount=1; info.pPushConstantRanges=&constants;
    if (vkCreatePipelineLayout(gpu.device,&info,nullptr,&entry.layout)!=VK_SUCCESS) return nullptr;
    VkShaderModuleCreateInfo shader{}; shader.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    shader.codeSize=program.code_bytes; shader.pCode=static_cast<const std::uint32_t*>(program.code);
    VkShaderModule module{};
    if (vkCreateShaderModule(gpu.device,&shader,nullptr,&module)!=VK_SUCCESS) return nullptr;
    VkComputePipelineCreateInfo compute{}; compute.sType=VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    compute.layout=entry.layout; compute.stage.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    compute.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT; compute.stage.module=module; compute.stage.pName="main";
    const auto status=vkCreateComputePipelines(gpu.device,VK_NULL_HANDLE,1,&compute,nullptr,&entry.pipeline);
    vkDestroyShaderModule(gpu.device,module,nullptr);
    if (status!=VK_SUCCESS) { entry.pipeline=VK_NULL_HANDLE; return nullptr; }
    return &entry;
  }
  bool reserve(VkDeviceSize bytes) {
    std::erase_if(jobs,[&](auto& job) {
      if (vkGetFenceStatus(gpu.device,job.fence)!=VK_SUCCESS) return false;
      destroy(job); return true;
    });
    // Back-pressure: every pending job keeps its input and output images alive, so
    // draws submitted faster than the GPU finishes them would grow VRAM without
    // bound. A new job first waits for the oldest beyond the in-flight limit.
    constexpr std::size_t kJobsInFlight=2;
    constexpr std::uint64_t kWaitNanoseconds=30'000'000'000ULL;
    while (jobs.size()>=kJobsInFlight) {
      if (vkWaitForFences(gpu.device,1,&jobs.front().fence,VK_TRUE,kWaitNanoseconds)!=VK_SUCCESS) return false;
      destroy(jobs.front()); jobs.erase(jobs.begin());
    }
    if (buffer && buffer->size>=bytes) return true;
    auto next=allocate_buffer(gpu,std::bit_ceil(bytes));
    if (!next) return false;
    buffer=std::move(next); return true;
  }
};
void image_barrier(VkCommandBuffer command, const GrVkImageInfo& image, VkImageLayout next) {
  VkImageMemoryBarrier barrier{}; barrier.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
  barrier.srcAccessMask=image.fImageLayout==VK_IMAGE_LAYOUT_UNDEFINED ? 0 : VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
  barrier.dstAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
  barrier.oldLayout=image.fImageLayout; barrier.newLayout=next;
  barrier.srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED; barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
  barrier.image=image.fImage; barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
  vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,1,&barrier);
}
void memory_barrier(VkCommandBuffer command) {
  VkMemoryBarrier barrier{}; barrier.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER;
  barrier.srcAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
  barrier.dstAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
  vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,1,&barrier,0,nullptr,0,nullptr);
}
// Caches cleared while their jobs still run (a render-cache clear after an edit, or the navigation
// base level finishing a step). Destroying one waits for its fences: on the UI thread that held the
// canvas for the GPU's whole backlog. They wait here instead and go once their jobs are done. Never
// destroyed: the device may be gone by static destruction.
struct RetiredComputeCaches {
  std::mutex mutex;
  std::vector<std::unique_ptr<ComputeCache>> caches;
  void collect() {
    std::vector<std::unique_ptr<ComputeCache>> finished;  // destroyed outside the lock
    const std::scoped_lock lock(mutex);
    for (auto& cache : caches)
      if (!cache->busy()) finished.push_back(std::move(cache));
    std::erase(caches, nullptr);
  }
};
RetiredComputeCaches& retired_compute_caches() {
  static auto* retired = new RetiredComputeCaches;
  return *retired;
}
// The render-cache slot: hands a busy cache to the retired list instead of waiting for it.
struct ComputeCacheSlot {
  std::unique_ptr<ComputeCache> cache = std::make_unique<ComputeCache>();
  ComputeCacheSlot() = default;
  ComputeCacheSlot(const ComputeCacheSlot&) = delete;
  ComputeCacheSlot& operator=(const ComputeCacheSlot&) = delete;
  ~ComputeCacheSlot() {
    auto& retired = retired_compute_caches();
    retired.collect();
    if (!cache || !cache->busy()) return;
    const std::scoped_lock lock(retired.mutex);
    retired.caches.push_back(std::move(cache));
  }
};
}
bool run_buffer_compute(SkSurface& output, const sk_sp<SkImage>& input, BufferComputeJob params) {
  auto* context=GrAsDirectContext(output.recordingContext());
  if (!context || !input || !params.program) return false;
  const auto gpu=find_vulkan_devices(*context);
  if (!gpu || !gpu->queue) return false;
  retired_compute_caches().collect();
  auto& cache=*render_caches().get<ComputeCacheSlot>().cache;
  if (!cache.initialize(*gpu) || !cache.reserve(params.bytes)) return false;
  // Passes may run further programs over the same buffers and constants. Every
  // pipeline is created before any is looked up: creation grows the cache.
  for (const auto& pass:params.passes) {
    if (!pass.program) continue;
    if (pass.program->constant_words!=params.program->constant_words || !cache.pipeline(*pass.program)) return false;
  }
  const auto* program=cache.pipeline(*params.program);
  if (!program) return false;
  std::vector<const Pipeline*> pass_pipelines;
  pass_pipelines.reserve(params.passes.size());
  for (const auto& pass:params.passes) pass_pipelines.push_back(pass.program ? cache.pipeline(*pass.program) : program);
  GrBackendTexture source;
  GrSurfaceOrigin origin{};
  if (!SkImages::GetBackendTextureFromImage(input,&source,true,&origin)) return false;
  auto destination=SkSurfaces::GetBackendTexture(&output,SkSurfaces::BackendHandleAccess::kDiscardWrite);
  // Further inputs: RGBA F16 or F32 images copied beside the main input.
  struct ExtraInput { GrBackendTexture texture; GrVkImageInfo info{}; std::uint32_t texel{}; const BufferComputeInput* spec{}; };
  std::vector<ExtraInput> extras;
  for (const auto& extra:params.inputs) {
    ExtraInput entry; entry.spec=&extra;
    GrSurfaceOrigin extra_origin{};
    if (!extra.image || !SkImages::GetBackendTextureFromImage(extra.image,&entry.texture,true,&extra_origin)) return false;
    params.constants.at(extra.bottom_up_word)=extra_origin==kBottomLeft_GrSurfaceOrigin;
    extras.push_back(entry);
  }
  context->flushAndSubmit();
  for (auto& entry:extras) {
    if (!GrBackendTextures::GetVkImageInfo(entry.texture,&entry.info)) return false;
    if (entry.info.fFormat==VK_FORMAT_R16G16B16A16_SFLOAT) entry.texel=8;
    else if (entry.info.fFormat==VK_FORMAT_R32G32B32A32_SFLOAT) entry.texel=16;
    else return false;
    if (entry.spec->pitch%entry.texel!=0) return false;
  }
  GrVkImageInfo from{},to{};
  if (!GrBackendTextures::GetVkImageInfo(source,&from) || !GrBackendTextures::GetVkImageInfo(destination,&to) ||
      from.fFormat!=VK_FORMAT_R16G16B16A16_SFLOAT || to.fFormat!=from.fFormat) return false;
  params.constants.at(params.input_bottom_up_word)=origin==kBottomLeft_GrSurfaceOrigin;
  const auto* store=dynamic_cast<const VulkanBufferComputeStore*>(params.store.get());
  if (params.store && (!store || store->buffer().device!=gpu->device)) return false;
  cache.jobs.reserve(cache.jobs.size() + 1);
  Job job; job.buffer=cache.buffer; job.input=input; job.output=sk_ref_sp(&output);
  job.store=params.store;
  for (const auto& extra:params.inputs) job.inputs.push_back(extra.image);
  const auto fail=[&] { cache.destroy(job); return false; };
  VkCommandBufferAllocateInfo allocation{}; allocation.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
  allocation.commandPool=cache.commands; allocation.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY; allocation.commandBufferCount=1;
  if (vkAllocateCommandBuffers(gpu->device,&allocation,&job.command)!=VK_SUCCESS) return fail();
  VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,2};
  VkDescriptorPoolCreateInfo pool{}; pool.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  pool.maxSets=1; pool.poolSizeCount=1; pool.pPoolSizes=&size;
  if (vkCreateDescriptorPool(gpu->device,&pool,nullptr,&job.descriptors)!=VK_SUCCESS) return fail();
  VkDescriptorSetAllocateInfo set_info{}; set_info.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
  set_info.descriptorPool=job.descriptors; set_info.descriptorSetCount=1; set_info.pSetLayouts=&cache.descriptors;
  VkDescriptorSet set{};
  if (vkAllocateDescriptorSets(gpu->device,&set_info,&set)!=VK_SUCCESS) return fail();
  const VkBuffer store_buffer=store ? store->buffer().buffer : job.buffer->buffer;
  const VkDescriptorBufferInfo buffers[2]{{job.buffer->buffer,0,job.buffer->size},
      {store_buffer,0,store ? store->buffer().size : job.buffer->size}};
  VkWriteDescriptorSet writes[2]{};
  for (std::uint32_t binding=0;binding<2;++binding) {
    auto& write=writes[binding]; write.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet=set; write.dstBinding=binding; write.descriptorCount=1;
    write.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; write.pBufferInfo=&buffers[binding];
  }
  vkUpdateDescriptorSets(gpu->device,2,writes,0,nullptr);
  VkCommandBufferBeginInfo begin{}; begin.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  if (vkBeginCommandBuffer(job.command,&begin)!=VK_SUCCESS) return fail();
  memory_barrier(job.command);
  image_barrier(job.command,from,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
  image_barrier(job.command,to,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  VkBufferImageCopy copy{}; copy.bufferRowLength=params.pitch/8; copy.bufferImageHeight=params.height;
  copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1}; copy.imageExtent={params.width,params.height,1};
  vkCmdCopyImageToBuffer(job.command,from.fImage,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,job.buffer->buffer,1,&copy);
  for (auto& extra:extras) {
    image_barrier(job.command,extra.info,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    VkBufferImageCopy region{}; region.bufferOffset=extra.spec->offset;
    region.bufferRowLength=extra.spec->pitch/extra.texel;
    region.bufferImageHeight=static_cast<std::uint32_t>(extra.spec->image->height());
    region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
    region.imageExtent={static_cast<std::uint32_t>(extra.spec->image->width()),region.bufferImageHeight,1};
    vkCmdCopyImageToBuffer(job.command,extra.info.fImage,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,job.buffer->buffer,1,&region);
    extra.info.fImageLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    image_barrier(job.command,extra.info,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  }
  const Pipeline* bound=nullptr;
  for (std::size_t index=0;index<params.passes.size();++index) {
    const auto& pass=params.passes[index];
    const auto* pass_program=pass_pipelines[index];
    if (pass_program!=bound) {
      vkCmdBindPipeline(job.command,VK_PIPELINE_BIND_POINT_COMPUTE,pass_program->pipeline);
      vkCmdBindDescriptorSets(job.command,VK_PIPELINE_BIND_POINT_COMPUTE,pass_program->layout,0,1,&set,0,nullptr);
      bound=pass_program;
    }
    memory_barrier(job.command); params.constants.at(params.phase_word)=pass.phase;
    vkCmdPushConstants(job.command,pass_program->layout,VK_SHADER_STAGE_COMPUTE_BIT,0,
        static_cast<std::uint32_t>(params.constants.size()*4),params.constants.data());
    if (pass.indirect>=0) vkCmdDispatchIndirect(job.command,pass.indirect_in_store ? store_buffer : job.buffer->buffer,
        static_cast<VkDeviceSize>(pass.indirect));
    else vkCmdDispatch(job.command,pass.groups_x,pass.groups_y,1);
  }
  memory_barrier(job.command); copy.bufferOffset=params.output;
  vkCmdCopyBufferToImage(job.command,job.buffer->buffer,to.fImage,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);
  from.fImageLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL; to.fImageLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  image_barrier(job.command,from,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  image_barrier(job.command,to,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  if (vkEndCommandBuffer(job.command)!=VK_SUCCESS) return fail();
  VkFenceCreateInfo fence{}; fence.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
  if (vkCreateFence(gpu->device,&fence,nullptr,&job.fence)!=VK_SUCCESS) return fail();
  VkSubmitInfo submit{}; submit.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO; submit.commandBufferCount=1; submit.pCommandBuffers=&job.command;
  if (vkQueueSubmit(gpu->queue,1,&submit,job.fence)!=VK_SUCCESS) return fail();
  GrBackendTextures::SetVkImageLayout(&source,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  GrBackendTextures::SetVkImageLayout(&destination,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  for (auto& extra:extras) GrBackendTextures::SetVkImageLayout(&extra.texture,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
  cache.jobs.push_back(std::move(job));
  return true;
}
std::shared_ptr<BufferComputeStore> make_buffer_compute_store(SkSurface& surface, std::uint64_t bytes) {
  auto* context=GrAsDirectContext(surface.recordingContext());
  if (!context) return nullptr;
  const auto gpu=find_vulkan_devices(*context);
  if (!gpu) return nullptr;
  auto buffer=allocate_buffer(*gpu,bytes);
  if (!buffer) return nullptr;
  return std::make_shared<VulkanBufferComputeStore>(std::move(buffer));
}
}
