#include "recording_vulkan.hpp"
#include "recording_dma.hpp"
#include "recording_gpu_frame.hpp"
#include "recording_convert_spirv.hpp"
#include "video_vulkan_device.hpp"
#include "video_codec.hpp"
extern "C" {
#include <libavutil/hwcontext.h>
#include <libavutil/hwcontext_vulkan.h>
}
#include <spa/param/video/raw.h>
#include <unistd.h>
#include <algorithm>
#include <array>
#include <cstring>

namespace vecto::application {
RecordingGpuFrame::~RecordingGpuFrame() { av_frame_free(&frame); }

void wait_recording_gpu_frame(const RecordingGpuFrame& gpu) {
  auto* frames = reinterpret_cast<AVHWFramesContext*>(gpu.frame->hw_frames_ctx->data);
  auto* vulkan = static_cast<AVVulkanFramesContext*>(frames->hwctx);
  auto* device = static_cast<AVVulkanDeviceContext*>(frames->device_ctx->hwctx);
  auto* frame = reinterpret_cast<AVVkFrame*>(gpu.frame->data[0]);
  vulkan->lock_frame(frames, frame);
  const VkSemaphore semaphore = frame->sem[0];
  const std::uint64_t value = frame->sem_value[0];
  vulkan->unlock_frame(frames, frame);
  VkSemaphoreWaitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO};
  wait.semaphoreCount = 1;
  wait.pSemaphores = &semaphore;
  wait.pValues = &value;
  recording_vk_check(vkWaitSemaphores(device->act_dev, &wait, UINT64_MAX), "Complete recording surface work");
}
namespace {
bool extension(const AVVulkanDeviceContext& context, const char* name) {
  for (int i = 0; i < context.nb_enabled_dev_extensions; ++i) {
    if (std::strcmp(context.enabled_dev_extensions[i], name) == 0) return true;
  }
  return false;
}
void barrier(VkCommandBuffer command, VkImage image, VkImageLayout before, VkImageLayout after,
    VkAccessFlags2 source, VkAccessFlags2 destination, unsigned from = VK_QUEUE_FAMILY_IGNORED,
    unsigned to = VK_QUEUE_FAMILY_IGNORED) {
  VkImageMemoryBarrier2 transition{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
  transition.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  transition.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  transition.srcAccessMask = source;
  transition.dstAccessMask = destination;
  transition.oldLayout = before;
  transition.newLayout = after;
  transition.srcQueueFamilyIndex = from;
  transition.dstQueueFamilyIndex = to;
  transition.image = image;
  transition.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
  dependency.imageMemoryBarrierCount = 1;
  dependency.pImageMemoryBarriers = &transition;
  vkCmdPipelineBarrier2(command, &dependency);
}
// The conversion shader cannot write the encoder's NV12 surfaces directly: video
// images may only use the usage/creation flags reported for their video format,
// and drivers need not report STORAGE (NVIDIA 580 does not). The shader writes
// these plain R8 (luma) and RG8 (chroma) images, which are copied into the planes.
struct ConversionPlanes final {
  VkDevice device{};
  std::array<VkImage, 2> images{};
  std::array<VkDeviceMemory, 2> memory{};
  std::array<VkImageView, 2> views{};
  std::array<VkExtent3D, 2> extents{};

  ConversionPlanes() = default;
  ConversionPlanes(const ConversionPlanes&) = delete;
  ConversionPlanes& operator=(const ConversionPlanes&) = delete;
  ~ConversionPlanes() { reset(); }

  void reset() {
    for (unsigned i = 0; i < images.size(); ++i) {
      if (views[i]) vkDestroyImageView(device, views[i], nullptr);
      if (images[i]) vkDestroyImage(device, images[i], nullptr);
      if (memory[i]) vkFreeMemory(device, memory[i], nullptr);
      views[i] = VK_NULL_HANDLE;
      images[i] = VK_NULL_HANDLE;
      memory[i] = VK_NULL_HANDLE;
    }
  }

  void create(VkPhysicalDevice physical, VkDevice owner, unsigned width, unsigned height) {
    reset();
    device = owner;
    VkPhysicalDeviceMemoryProperties properties{};
    vkGetPhysicalDeviceMemoryProperties(physical, &properties);
    for (unsigned i = 0; i < images.size(); ++i) {
      extents[i] = {i ? width / 2 : width, i ? height / 2 : height, 1};
      VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
      image.imageType = VK_IMAGE_TYPE_2D;
      image.format = i ? VK_FORMAT_R8G8_UNORM : VK_FORMAT_R8_UNORM;
      image.extent = extents[i];
      image.mipLevels = 1;
      image.arrayLayers = 1;
      image.samples = VK_SAMPLE_COUNT_1_BIT;
      image.tiling = VK_IMAGE_TILING_OPTIMAL;
      image.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
      image.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
      recording_vk_check(vkCreateImage(device, &image, nullptr, &images[i]), "Create recording conversion plane");
      VkMemoryRequirements requirements{};
      vkGetImageMemoryRequirements(device, images[i], &requirements);
      std::uint32_t type = properties.memoryTypeCount;
      for (std::uint32_t candidate = 0; candidate < properties.memoryTypeCount; ++candidate) {
        const bool allowed = requirements.memoryTypeBits & (1U << candidate);
        const bool local = properties.memoryTypes[candidate].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        if (allowed && local) {
          type = candidate;
          break;
        }
      }
      if (type == properties.memoryTypeCount) throw std::runtime_error("No device memory for recording conversion");
      VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
      allocation.allocationSize = requirements.size;
      allocation.memoryTypeIndex = type;
      recording_vk_check(vkAllocateMemory(device, &allocation, nullptr, &memory[i]), "Allocate recording conversion plane");
      recording_vk_check(vkBindImageMemory(device, images[i], memory[i], 0), "Bind recording conversion plane");
      VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
      view.image = images[i];
      view.viewType = VK_IMAGE_VIEW_TYPE_2D;
      view.format = image.format;
      view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
      recording_vk_check(vkCreateImageView(device, &view, nullptr, &views[i]), "View recording conversion plane");
    }
  }
};
} // namespace

struct RecordingVulkan::Impl final {
  AVBufferRef* device_ref{};
  AVBufferRef* frames_ref{};
  AVVulkanDeviceContext* context{};
  VideoVulkanQueue* queue{};
  VkDevice device{};
  int drm_node{-1};
  std::vector<RecordingGpuFormat> formats;
  std::array<AVFrame*, 8> surfaces{};
  VkCommandPool commands{};
  VkCommandBuffer command{};
  VkFence fence{};
  VkDescriptorSetLayout descriptor_layout{};
  VkDescriptorPool descriptors{};
  VkDescriptorSet descriptor{};
  VkPipelineLayout layout{};
  VkPipeline pipeline{};
  VkSampler sampler{};
  std::uint32_t spa_format{};
  std::uint64_t modifier{};
  unsigned width{}, height{}, plane_count{};
  CaptureArea crop;
  ConversionPlanes conversion;

  ~Impl() {
    reset_frames();
    conversion.reset();
    if (pipeline) vkDestroyPipeline(device, pipeline, nullptr);
    if (layout) vkDestroyPipelineLayout(device, layout, nullptr);
    if (sampler) vkDestroySampler(device, sampler, nullptr);
    if (descriptors) vkDestroyDescriptorPool(device, descriptors, nullptr);
    if (descriptor_layout) vkDestroyDescriptorSetLayout(device, descriptor_layout, nullptr);
    if (fence) vkDestroyFence(device, fence, nullptr);
    if (commands) vkDestroyCommandPool(device, commands, nullptr);
    if (drm_node >= 0) close(drm_node);
    av_buffer_unref(&device_ref);
  }
  void reset_frames() {
    for (auto*& frame : surfaces) av_frame_free(&frame);
    av_buffer_unref(&frames_ref);
  }
  unsigned planes(std::uint32_t format, std::uint64_t value) const {
    const auto candidates = recording_modifiers(context->phys_dev, recording_vk_format(format));
    const auto found = std::ranges::find(candidates, value, &VkDrmFormatModifierPropertiesEXT::drmFormatModifier);
    if (found == candidates.end()) throw std::runtime_error("Portal selected an unsupported DMA-BUF modifier");
    return found->drmFormatModifierPlaneCount;
  }
  void initialize() {
    device_ref = video_vulkan_device();
    if (!device_ref) throw std::runtime_error("Vulkan video device unavailable");
    auto* hardware = reinterpret_cast<AVHWDeviceContext*>(device_ref->data);
    context = static_cast<AVVulkanDeviceContext*>(hardware->hwctx);
    if (!context->device_features.features.shaderStorageImageExtendedFormats) {
      throw std::runtime_error("Recording R8/RG8 storage-image feature unavailable");
    }
    for (const auto* name : {VK_KHR_VIDEO_ENCODE_AV1_EXTENSION_NAME, VK_KHR_VIDEO_MAINTENANCE_1_EXTENSION_NAME,
         VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME, VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME,
         VK_KHR_EXTERNAL_SEMAPHORE_FD_EXTENSION_NAME,
         VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME}) {
      if (!extension(*context, name)) throw std::runtime_error(std::string("Recording device lacks ") + name);
    }
    if (!avcodec_find_encoder_by_name("av1_vulkan")) throw std::runtime_error("Vulkan AV1 encoder unavailable");
    queue = &video_vulkan_compute_queue(*hardware);
    device = context->act_dev;
    drm_node = recording_drm_node(context->phys_dev);
    for (const auto format : {SPA_VIDEO_FORMAT_BGRA, SPA_VIDEO_FORMAT_BGRx, SPA_VIDEO_FORMAT_RGBA, SPA_VIDEO_FORMAT_RGBx}) {
      RecordingGpuFormat supported;
      supported.spa_format = format;
      for (const auto& item : recording_modifiers(context->phys_dev, recording_vk_format(format))) {
        supported.modifiers.push_back(item.drmFormatModifier);
      }
      if (!supported.modifiers.empty()) formats.push_back(std::move(supported));
    }
    if (formats.empty()) throw std::runtime_error("No importable capture DMA-BUF modifiers");
    VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    pool.queueFamilyIndex = queue->family;
    recording_vk_check(vkCreateCommandPool(device, &pool, nullptr, &commands), "Create recording commands");
    VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocate.commandPool = commands;
    allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocate.commandBufferCount = 1;
    recording_vk_check(vkAllocateCommandBuffers(device, &allocate, &command), "Allocate recording command");
    VkFenceCreateInfo signal{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    recording_vk_check(vkCreateFence(device, &signal, nullptr, &fence), "Create recording fence");
    const std::array<VkDescriptorSetLayoutBinding, 3> bindings{{
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}}};
    VkDescriptorSetLayoutCreateInfo binding_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    binding_info.bindingCount = unsigned(bindings.size());
    binding_info.pBindings = bindings.data();
    recording_vk_check(vkCreateDescriptorSetLayout(device, &binding_info, nullptr, &descriptor_layout), "Recording bindings");
    const std::array<VkDescriptorPoolSize, 2> sizes{{
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2}}};
    VkDescriptorPoolCreateInfo descriptor_pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    descriptor_pool.maxSets = 1;
    descriptor_pool.poolSizeCount = unsigned(sizes.size());
    descriptor_pool.pPoolSizes = sizes.data();
    recording_vk_check(vkCreateDescriptorPool(device, &descriptor_pool, nullptr, &descriptors), "Recording descriptor pool");
    VkDescriptorSetAllocateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    set.descriptorPool = descriptors;
    set.descriptorSetCount = 1;
    set.pSetLayouts = &descriptor_layout;
    recording_vk_check(vkAllocateDescriptorSets(device, &set, &descriptor), "Recording descriptor set");
    const VkPushConstantRange constants{VK_SHADER_STAGE_COMPUTE_BIT, 0, 4 * sizeof(int)};
    VkPipelineLayoutCreateInfo pipeline_layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pipeline_layout.setLayoutCount = 1;
    pipeline_layout.pSetLayouts = &descriptor_layout;
    pipeline_layout.pushConstantRangeCount = 1;
    pipeline_layout.pPushConstantRanges = &constants;
    recording_vk_check(vkCreatePipelineLayout(device, &pipeline_layout, nullptr, &layout), "Recording pipeline layout");
    const auto code = recording_convert_spirv();
    VkShaderModuleCreateInfo shader_info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    shader_info.codeSize = code.size_bytes();
    shader_info.pCode = code.data();
    VkShaderModule shader{};
    recording_vk_check(vkCreateShaderModule(device, &shader_info, nullptr, &shader), "Recording conversion shader");
    VkComputePipelineCreateInfo compute{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    compute.layout = layout;
    compute.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    compute.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    compute.stage.module = shader;
    compute.stage.pName = "main";
    const auto result = vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &compute, nullptr, &pipeline);
    vkDestroyShaderModule(device, shader, nullptr);
    recording_vk_check(result, "Create recording conversion pipeline");
    VkSamplerCreateInfo sample{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    sample.magFilter = sample.minFilter = VK_FILTER_NEAREST;
    sample.addressModeU = sample.addressModeV = sample.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    recording_vk_check(vkCreateSampler(device, &sample, nullptr, &sampler), "Recording pixel sampler");
  }
  void configure(std::uint32_t format, std::uint64_t value, unsigned w, unsigned h, CaptureArea area) {
    reset_frames();
    spa_format = format;
    modifier = value;
    width = w;
    height = h;
    crop = area;
    plane_count = planes(format, value);
    av_log(nullptr, AV_LOG_INFO, "Recording DMA-BUF: format %u modifier %llu, %ux%u, %u planes, crop %d,%d %dx%d\n",
        format, static_cast<unsigned long long>(value), w, h, plane_count, crop.x, crop.y, crop.width, crop.height);
    frames_ref = av_hwframe_ctx_alloc(device_ref);
    if (!frames_ref) throw std::bad_alloc();
    auto* frames = reinterpret_cast<AVHWFramesContext*>(frames_ref->data);
    frames->format = AV_PIX_FMT_VULKAN;
    frames->sw_format = AV_PIX_FMT_NV12;
    frames->width = (crop.width + 1) & ~1;
    frames->height = (crop.height + 1) & ~1;
    auto* vulkan = static_cast<AVVulkanFramesContext*>(frames->hwctx);
    vulkan->format[0] = VK_FORMAT_G8_B8R8_2PLANE_420_UNORM;
    // Exactly the usage the encoder source needs: filled by a transfer copy.
    vulkan->usage = static_cast<VkImageUsageFlagBits>(
        VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_VIDEO_ENCODE_SRC_BIT_KHR);
    video_check(av_hwframe_ctx_init(frames_ref), "Initialize recording GPU surfaces");
    if (vulkan->usage != (VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_VIDEO_ENCODE_SRC_BIT_KHR)) {
      throw std::runtime_error("Recording NV12 encode surfaces got unsupported extra usage");
    }
    conversion.create(context->phys_dev, device, unsigned(frames->width), unsigned(frames->height));
  }
  std::shared_ptr<RecordingGpuFrame> convert(const spa_buffer& buffer) {
    RecordingDmaImage source(context->phys_dev, device, recording_vk_format(spa_format),
        modifier, width, height, plane_count, buffer, drm_node);
    AVFrame* output{};
    for (auto*& slot : surfaces) {
      if (!slot) {
        slot = av_frame_alloc();
        if (!slot) throw std::bad_alloc();
        video_check(av_hwframe_get_buffer(frames_ref, slot, 0), "Allocate bounded recording surface");
      }
      if (av_frame_is_writable(slot)) {
        output = slot;
        break;
      }
    }
    // Capture is newest-frame-only. The encoder clock duplicates the previous
    // surface if all eight are referenced, without growing the GPU pool.
    if (!output) {
      source.release();
      return {};
    }
    auto* frame = reinterpret_cast<AVVkFrame*>(output->data[0]);
    auto* frames = reinterpret_cast<AVHWFramesContext*>(frames_ref->data);
    auto* vulkan = static_cast<AVVulkanFramesContext*>(frames->hwctx);
    bool locked = false;
    bool submitted = false;
    try {
      const std::array<VkDescriptorImageInfo, 3> images{{
          {sampler, source.view, VK_IMAGE_LAYOUT_GENERAL},
          {VK_NULL_HANDLE, conversion.views[0], VK_IMAGE_LAYOUT_GENERAL},
          {VK_NULL_HANDLE, conversion.views[1], VK_IMAGE_LAYOUT_GENERAL}}};
      std::array<VkWriteDescriptorSet, 3> writes{};
      for (unsigned i = 0; i < writes.size(); ++i) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = descriptor;
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = i ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[i].pImageInfo = &images[i];
      }
      vkUpdateDescriptorSets(device, unsigned(writes.size()), writes.data(), 0, nullptr);
      recording_vk_check(vkResetFences(device, 1, &fence), "Reset recording fence");
      recording_vk_check(vkResetCommandBuffer(command, 0), "Reset recording command");
      VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
      begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
      recording_vk_check(vkBeginCommandBuffer(command, &begin), "Begin recording conversion");
      vulkan->lock_frame(frames, frame);
      locked = true;
      if (frame->queue_family[0] != VK_QUEUE_FAMILY_IGNORED && frame->queue_family[0] != queue->family) {
        throw std::runtime_error("Recording surface is not shared with its compute queue");
      }
      barrier(command, source.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
          0, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_QUEUE_FAMILY_FOREIGN_EXT, queue->family);
      // The previous frame's copy completed (fence), so the planes' old contents
      // are discarded; the shader overwrites the whole crop.
      for (auto image : conversion.images) {
        barrier(command, image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
            0, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
      }
      vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
      vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &descriptor, 0, nullptr);
      const std::array<int, 4> constants{crop.x, crop.y, crop.width, crop.height};
      vkCmdPushConstants(command, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(constants), constants.data());
      vkCmdDispatch(command, unsigned(crop.width + 15) / 16, unsigned(crop.height + 15) / 16, 1);
      for (auto image : conversion.images) {
        barrier(command, image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
      }
      barrier(command, frame->img[0], frame->layout[0], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
          frame->access[0], VK_ACCESS_2_TRANSFER_WRITE_BIT);
      for (unsigned i = 0; i < conversion.images.size(); ++i) {
        VkImageCopy copy{};
        copy.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.dstSubresource = {VkImageAspectFlags(i ? VK_IMAGE_ASPECT_PLANE_1_BIT : VK_IMAGE_ASPECT_PLANE_0_BIT), 0, 0, 1};
        copy.extent = conversion.extents[i];
        vkCmdCopyImage(command, conversion.images[i], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            frame->img[0], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
      }
      barrier(command, source.image, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL,
          VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, 0, queue->family, VK_QUEUE_FAMILY_FOREIGN_EXT);
      recording_vk_check(vkEndCommandBuffer(command), "End recording conversion");
      const auto next = frame->sem_value[0] + 1;
      VkSemaphoreSubmitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
      wait.semaphore = frame->sem[0];
      wait.value = frame->sem_value[0];
      wait.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
      auto signal = wait;
      signal.value = next;
      VkCommandBufferSubmitInfo work{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
      work.commandBuffer = command;
      VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
      std::array<VkSemaphoreSubmitInfo, 5> waits{};
      waits[0] = wait;
      for (unsigned i = 0; i < source.acquire_count; ++i) {
        waits[i + 1] = {VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
        waits[i + 1].semaphore = source.acquire[i];
        waits[i + 1].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
      }
      submit.waitSemaphoreInfoCount = source.acquire_count + 1;
      submit.signalSemaphoreInfoCount = 1;
      submit.pWaitSemaphoreInfos = waits.data();
      submit.pSignalSemaphoreInfos = &signal;
      submit.commandBufferInfoCount = 1;
      submit.pCommandBufferInfos = &work;
      {
        std::lock_guard lock(queue->mutex);
        recording_vk_check(vkQueueSubmit2(queue->queue, 1, &submit, fence), "Submit recording conversion");
      }
      submitted = true;
      frame->sem_value[0] = next;
      frame->layout[0] = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
      // The timeline makes the copy's writes available to FFmpeg's encode queue,
      // which need not support shader stages. Keep its acquire mask queue-neutral.
      frame->access[0] = VK_ACCESS_2_MEMORY_WRITE_BIT;
      vulkan->unlock_frame(frames, frame);
      locked = false;
      recording_vk_check(vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX), "Complete recording conversion");
      submitted = false;
      source.release();
    } catch (...) {
      if (locked) vulkan->unlock_frame(frames, frame);
      if (submitted) vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX);
      throw;
    }
    auto* retained = av_frame_clone(output);
    if (!retained) throw std::bad_alloc();
    retained->width = crop.width;
    retained->height = crop.height;
    retained->color_range = AVCOL_RANGE_MPEG;
    retained->colorspace = AVCOL_SPC_BT709;
    retained->color_primaries = AVCOL_PRI_BT709;
    retained->color_trc = AVCOL_TRC_IEC61966_2_1;
    retained->chroma_location = AVCHROMA_LOC_CENTER;
    return std::make_shared<RecordingGpuFrame>(retained);
  }
};
RecordingVulkan::RecordingVulkan() : impl_(std::make_unique<Impl>()) { impl_->initialize(); }
RecordingVulkan::~RecordingVulkan() = default;
const std::vector<RecordingGpuFormat>& RecordingVulkan::formats() const { return impl_->formats; }
unsigned RecordingVulkan::planes(std::uint32_t format, std::uint64_t modifier) const { return impl_->planes(format, modifier); }
bool RecordingVulkan::explicit_sync() const { return impl_->drm_node >= 0; }
void RecordingVulkan::configure(std::uint32_t format, std::uint64_t modifier, unsigned width,
    unsigned height, CaptureArea crop) { impl_->configure(format, modifier, width, height, crop); }
std::shared_ptr<RecordingGpuFrame> RecordingVulkan::convert(const spa_buffer& buffer) { return impl_->convert(buffer); }
} // namespace vecto::application
