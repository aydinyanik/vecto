#include "thickness_vulkan.hpp"
#include "thickness_kernels_spirv.hpp"

#include "include/core/SkColorSpace.h"
#include "include/core/SkImage.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/vk/GrVkBackendSurface.h"
#include "include/gpu/ganesh/vk/GrVkTypes.h"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace vecto::renderer::linux_platform {
namespace {
constexpr std::uint32_t kBindings = 9, kBuckets = 1024, kDispatchWord = 8 + 2 * kBuckets, kCounterWords = kDispatchWord + 16;
constexpr std::uint32_t kMaxSteps = 256;

struct Push final {
  std::uint32_t edge_count, record_capacity, piece_capacity, max_steps;
  float radius_limit, value_scale, pixel_world, pad;
  float origin[2], x_step[2], y_step[2];
  std::uint32_t size[2];
};
static_assert(sizeof(Push) == 64);
struct GpuEdge final { float a[2], b[2]; std::uint32_t previous, next, pad[2]; };

struct Buffer final {
  VkBuffer buffer{};
  VkDeviceMemory memory{};
  void* mapped{};
  VkDeviceSize size{};
};

// The image handed to Skia; freed when Skia releases its borrow.
struct Released final {
  VkDevice device{};
  VkImage image{};
  VkDeviceMemory memory{};
};
void release_image(void* context) {
  auto* released = static_cast<Released*>(context);
  vkDestroyImage(released->device, released->image, nullptr);
  vkFreeMemory(released->device, released->memory, nullptr);
  delete released;
}

class VulkanThicknessCompute final : public detail::ThicknessCompute {
 public:
  explicit VulkanThicknessCompute(const SharedVulkanContext& context);
  ~VulkanThicknessCompute() override;
  VulkanThicknessCompute(const VulkanThicknessCompute&) = delete;
  VulkanThicknessCompute& operator=(const VulkanThicknessCompute&) = delete;

  [[nodiscard]] bool valid() const noexcept { return valid_; }
  sk_sp<SkImage> image(const std::vector<core::thickness::Edge>& edges, double radius_limit,
                       const core::thickness::Grid& grid, float scale) override;
  std::uint64_t epoch() const noexcept override { return epoch_; }

 private:
  bool initialize();
  std::uint32_t memory_type(std::uint32_t bits, VkMemoryPropertyFlags want) const;
  // Grows `buffer` to hold `size` bytes; `grown` reports a reallocation.
  bool reserve(Buffer& buffer, VkDeviceSize size, VkBufferUsageFlags usage, bool host, bool* grown = nullptr);
  void destroy(Buffer& buffer);
  void barrier(VkPipelineStageFlags dst, VkAccessFlags access);
  void finish_previous();

  VkDevice device_{};
  VkPhysicalDevice physical_{};
  VkQueue queue_{};
  std::uint32_t family_{};
  GrDirectContext* context_{};
  bool valid_{};
  std::uint64_t epoch_{1};
  std::uint32_t record_factor_{16}, piece_factor_{32};
  std::uint32_t max_groups_{};
  VkPhysicalDeviceMemoryProperties memory_{};
  VkDescriptorSetLayout set_layout_{};
  VkPipelineLayout layout_{};
  VkDescriptorPool pool_{};
  VkDescriptorSet set_{};
  std::array<VkPipeline, std::size_t(ThicknessKernel::count) + 1> pipelines_{};  // + suffix variant
  VkCommandPool commands_{};
  VkCommandBuffer command_{};
  VkFence fence_{};
  bool pending_{};
  bool stale_descriptors_{true};
  std::array<Buffer, kBindings> buffers_{};  // edges, records, pieces, sorted, counters, bounds, winding, result, packed
  Buffer readback_;
};

VulkanThicknessCompute::VulkanThicknessCompute(const SharedVulkanContext& context)
    : device_(context.device), physical_(context.physical), queue_(context.queue), family_(context.family),
      context_(context.context.get()) {
  valid_ = initialize();
}

std::uint32_t VulkanThicknessCompute::memory_type(std::uint32_t bits, VkMemoryPropertyFlags want) const {
  for (std::uint32_t i = 0; i < memory_.memoryTypeCount; ++i)
    if ((bits & (1U << i)) && (memory_.memoryTypes[i].propertyFlags & want) == want) return i;
  return memory_.memoryTypeCount;
}

bool VulkanThicknessCompute::initialize() {
  if (!device_ || !queue_ || !context_) return false;
  VkPhysicalDeviceSubgroupProperties subgroup{};
  subgroup.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES;
  VkPhysicalDeviceProperties2 properties{};
  properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
  properties.pNext = &subgroup;
  vkGetPhysicalDeviceProperties2(physical_, &properties);
  constexpr VkSubgroupFeatureFlags needed =
      VK_SUBGROUP_FEATURE_BASIC_BIT | VK_SUBGROUP_FEATURE_ARITHMETIC_BIT | VK_SUBGROUP_FEATURE_SHUFFLE_BIT;
  if (subgroup.subgroupSize < 32 || !(subgroup.supportedStages & VK_SHADER_STAGE_COMPUTE_BIT) ||
      (subgroup.supportedOperations & needed) != needed) return false;
  vkGetPhysicalDeviceMemoryProperties(physical_, &memory_);
  max_groups_ = std::min(properties.properties.limits.maxComputeWorkGroupCount[0],
                         properties.properties.limits.maxComputeWorkGroupCount[1]);

  std::array<VkDescriptorSetLayoutBinding, kBindings> bindings{};
  for (std::uint32_t i = 0; i < kBindings; ++i)
    bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
  VkDescriptorSetLayoutCreateInfo set_info{};
  set_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
  set_info.bindingCount = kBindings; set_info.pBindings = bindings.data();
  if (vkCreateDescriptorSetLayout(device_, &set_info, nullptr, &set_layout_) != VK_SUCCESS) return false;
  const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Push)};
  VkPipelineLayoutCreateInfo layout_info{};
  layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  layout_info.setLayoutCount = 1; layout_info.pSetLayouts = &set_layout_;
  layout_info.pushConstantRangeCount = 1; layout_info.pPushConstantRanges = &range;
  if (vkCreatePipelineLayout(device_, &layout_info, nullptr, &layout_) != VK_SUCCESS) return false;
  const VkDescriptorPoolSize pool_size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kBindings};
  VkDescriptorPoolCreateInfo pool_info{};
  pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  pool_info.maxSets = 1; pool_info.poolSizeCount = 1; pool_info.pPoolSizes = &pool_size;
  if (vkCreateDescriptorPool(device_, &pool_info, nullptr, &pool_) != VK_SUCCESS) return false;
  VkDescriptorSetAllocateInfo allocate{};
  allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
  allocate.descriptorPool = pool_; allocate.descriptorSetCount = 1; allocate.pSetLayouts = &set_layout_;
  if (vkAllocateDescriptorSets(device_, &allocate, &set_) != VK_SUCCESS) return false;

  for (std::size_t k = 0; k < pipelines_.size(); ++k) {
    const auto kernel = k < std::size_t(ThicknessKernel::count) ? ThicknessKernel(k) : ThicknessKernel::batchmax;
    const auto words = thickness_kernel_spirv(kernel);
    VkShaderModuleCreateInfo module_info{};
    module_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    module_info.codeSize = words.size_bytes(); module_info.pCode = words.data();
    VkShaderModule module{};
    if (vkCreateShaderModule(device_, &module_info, nullptr, &module) != VK_SUCCESS) return false;
    const std::uint32_t suffix = k == std::size_t(ThicknessKernel::count) ? 1 : 0;   // batchmax suffix pass
    const VkSpecializationMapEntry entry{0, 0, 4};
    const VkSpecializationInfo special{1, &entry, 4, &suffix};
    VkComputePipelineCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; info.stage.module = module; info.stage.pName = "main";
    info.stage.pSpecializationInfo = kernel == ThicknessKernel::batchmax ? &special : nullptr;
    info.layout = layout_;
    const auto result = vkCreateComputePipelines(device_, VK_NULL_HANDLE, 1, &info, nullptr, &pipelines_[k]);
    vkDestroyShaderModule(device_, module, nullptr);
    if (result != VK_SUCCESS) return false;
  }
  VkCommandPoolCreateInfo command_pool{};
  command_pool.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
  command_pool.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; command_pool.queueFamilyIndex = family_;
  if (vkCreateCommandPool(device_, &command_pool, nullptr, &commands_) != VK_SUCCESS) return false;
  VkCommandBufferAllocateInfo command_info{};
  command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
  command_info.commandPool = commands_; command_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; command_info.commandBufferCount = 1;
  if (vkAllocateCommandBuffers(device_, &command_info, &command_) != VK_SUCCESS) return false;
  VkFenceCreateInfo fence_info{};
  fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
  return vkCreateFence(device_, &fence_info, nullptr, &fence_) == VK_SUCCESS &&
      reserve(readback_, 16, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true);
}

VulkanThicknessCompute::~VulkanThicknessCompute() {
  if (!device_) return;
  if (pending_) vkWaitForFences(device_, 1, &fence_, VK_TRUE, UINT64_MAX);
  for (auto& buffer : buffers_) destroy(buffer);
  destroy(readback_);
  if (fence_) vkDestroyFence(device_, fence_, nullptr);
  if (commands_) vkDestroyCommandPool(device_, commands_, nullptr);
  for (auto pipeline : pipelines_) if (pipeline) vkDestroyPipeline(device_, pipeline, nullptr);
  if (pool_) vkDestroyDescriptorPool(device_, pool_, nullptr);
  if (layout_) vkDestroyPipelineLayout(device_, layout_, nullptr);
  if (set_layout_) vkDestroyDescriptorSetLayout(device_, set_layout_, nullptr);
}

void VulkanThicknessCompute::destroy(Buffer& buffer) {
  if (buffer.buffer) vkDestroyBuffer(device_, buffer.buffer, nullptr);
  if (buffer.memory) vkFreeMemory(device_, buffer.memory, nullptr);
  buffer = {};
}

bool VulkanThicknessCompute::reserve(Buffer& buffer, VkDeviceSize size, VkBufferUsageFlags usage, bool host, bool* grown) {
  if (buffer.buffer && buffer.size >= size) return true;
  if (grown) *grown = true;
  destroy(buffer);
  size = std::max<VkDeviceSize>(size + size / 2, 256);
  VkBufferCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  info.size = size; info.usage = usage; info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  if (vkCreateBuffer(device_, &info, nullptr, &buffer.buffer) != VK_SUCCESS) return false;
  VkMemoryRequirements requirements{};
  vkGetBufferMemoryRequirements(device_, buffer.buffer, &requirements);
  VkMemoryAllocateInfo allocation{};
  allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  allocation.allocationSize = requirements.size;
  allocation.memoryTypeIndex = memory_type(requirements.memoryTypeBits, host
      ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  if (allocation.memoryTypeIndex == memory_.memoryTypeCount ||
      vkAllocateMemory(device_, &allocation, nullptr, &buffer.memory) != VK_SUCCESS ||
      vkBindBufferMemory(device_, buffer.buffer, buffer.memory, 0) != VK_SUCCESS ||
      (host && vkMapMemory(device_, buffer.memory, 0, size, 0, &buffer.mapped) != VK_SUCCESS)) {
    destroy(buffer);
    return false;
  }
  buffer.size = size;
  return true;
}

void VulkanThicknessCompute::barrier(VkPipelineStageFlags dst, VkAccessFlags access) {
  VkMemoryBarrier memory{};
  memory.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
  memory.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
  memory.dstAccessMask = access;
  vkCmdPipelineBarrier(command_, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, dst, 0, 1, &memory,
                       0, nullptr, 0, nullptr);
}

// The previous job reused these buffers; it is normally done by the next draw.
// An overflow there grows the capacities and invalidates its images (epoch).
void VulkanThicknessCompute::finish_previous() {
  if (!pending_) return;
  vkWaitForFences(device_, 1, &fence_, VK_TRUE, UINT64_MAX);
  pending_ = false;
  std::uint32_t overflow{};
  std::memcpy(&overflow, static_cast<const std::uint8_t*>(readback_.mapped) + 8, 4);
  if (overflow & 1U) { record_factor_ *= 2; ++epoch_; }
  if (overflow & 4U) { piece_factor_ *= 2; ++epoch_; }
}

sk_sp<SkImage> VulkanThicknessCompute::image(const std::vector<core::thickness::Edge>& edges, double radius_limit,
                                             const core::thickness::Grid& grid, float scale) {
  if (!valid_ || edges.size() < 3 || grid.width == 0 || grid.height == 0 || !(scale > 0)) return {};
  finish_previous();
  vkResetFences(device_, 1, &fence_);
  // Kernels run in float: recentre on the edges so coordinates stay small.
  double cx = 0, cy = 0;
  for (const auto& e : edges) { cx += e.a.x; cy += e.a.y; }
  cx /= double(edges.size()); cy /= double(edges.size());
  const auto n = std::uint32_t(edges.size());
  // One workgroup per site and per 16x16 tile; larger jobs use the CPU engine.
  if (2 * std::uint64_t(n) > max_groups_ || (grid.width + 15) / 16 > max_groups_ || (grid.height + 15) / 16 > max_groups_)
    return {};
  Push push{};
  push.edge_count = n;
  push.record_capacity = record_factor_ * n + 1024;
  push.piece_capacity = static_cast<std::uint32_t>(
      std::min<std::uint64_t>(std::uint64_t(piece_factor_) * push.record_capacity, 1U << 24));
  push.max_steps = kMaxSteps;
  push.radius_limit = float(radius_limit);
  push.value_scale = scale;
  push.pixel_world = float(std::hypot(grid.x_step.x, grid.x_step.y));
  push.origin[0] = float(grid.origin.x - cx); push.origin[1] = float(grid.origin.y - cy);
  push.x_step[0] = float(grid.x_step.x); push.x_step[1] = float(grid.x_step.y);
  push.y_step[0] = float(grid.y_step.x); push.y_step[1] = float(grid.y_step.y);
  push.size[0] = std::uint32_t(grid.width); push.size[1] = std::uint32_t(grid.height);
  const VkDeviceSize pixels = VkDeviceSize(grid.width) * grid.height;
  constexpr VkBufferUsageFlags storage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
  const std::array<VkDeviceSize, kBindings> sizes{
      n * sizeof(GpuEdge), VkDeviceSize(push.record_capacity) * 48, VkDeviceSize(push.piece_capacity) * 16,
      VkDeviceSize(push.piece_capacity) * 16, kCounterWords * 4, VkDeviceSize(push.piece_capacity) * 32,
      VkDeviceSize(grid.width + 1) * grid.height * 4, pixels * 4, pixels * 4};
  const std::array<VkBufferUsageFlags, kBindings> usages{
      storage, storage, storage, storage,
      storage | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
      storage, storage | VK_BUFFER_USAGE_TRANSFER_DST_BIT, storage, storage | VK_BUFFER_USAGE_TRANSFER_SRC_BIT};
  // A regrown buffer may reuse its old handle value with new memory: rebind
  // after any reallocation (even one of a failed call), never by comparing handles.
  for (std::uint32_t i = 0; i < kBindings; ++i)
    if (!reserve(buffers_[i], sizes[i], usages[i], i == 0, &stale_descriptors_)) return {};
  if (stale_descriptors_) {
    stale_descriptors_ = false;
    std::array<VkDescriptorBufferInfo, kBindings> infos{};
    std::array<VkWriteDescriptorSet, kBindings> writes{};
    for (std::uint32_t i = 0; i < kBindings; ++i) {
      infos[i] = {buffers_[i].buffer, 0, VK_WHOLE_SIZE};
      writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      writes[i].dstSet = set_; writes[i].dstBinding = i; writes[i].descriptorCount = 1;
      writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; writes[i].pBufferInfo = &infos[i];
    }
    vkUpdateDescriptorSets(device_, kBindings, writes.data(), 0, nullptr);
  }
  auto* uploaded = static_cast<GpuEdge*>(buffers_[0].mapped);
  for (std::uint32_t i = 0; i < n; ++i) {
    const auto& e = edges[i];
    uploaded[i] = {{float(e.a.x - cx), float(e.a.y - cy)}, {float(e.b.x - cx), float(e.b.y - cy)}, e.previous, e.next, {0, 0}};
  }

  // The result image, sampled by Skia once this job's final barrier passes.
  VkImageCreateInfo image_info{};
  image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
  image_info.imageType = VK_IMAGE_TYPE_2D; image_info.format = VK_FORMAT_R16G16_SFLOAT;
  image_info.extent = {push.size[0], push.size[1], 1}; image_info.mipLevels = 1; image_info.arrayLayers = 1;
  image_info.samples = VK_SAMPLE_COUNT_1_BIT; image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
  // Ganesh wraps only images with both transfer bits (check_image_info).
  image_info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
  image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE; image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  auto released = std::make_unique<Released>();
  released->device = device_;
  if (vkCreateImage(device_, &image_info, nullptr, &released->image) != VK_SUCCESS) return {};
  VkMemoryRequirements requirements{};
  vkGetImageMemoryRequirements(device_, released->image, &requirements);
  VkMemoryAllocateInfo allocation{};
  allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  allocation.allocationSize = requirements.size;
  allocation.memoryTypeIndex = memory_type(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  if (allocation.memoryTypeIndex == memory_.memoryTypeCount ||
      vkAllocateMemory(device_, &allocation, nullptr, &released->memory) != VK_SUCCESS ||
      vkBindImageMemory(device_, released->image, released->memory, 0) != VK_SUCCESS) {
    if (released->memory) vkFreeMemory(device_, released->memory, nullptr);
    vkDestroyImage(device_, released->image, nullptr);
    return {};
  }

  // Wrap before recording any work: on refusal Skia already ran release_image,
  // and nothing in flight uses the image yet.
  GrVkImageInfo info;
  info.fImage = released->image;
  info.fAlloc.fMemory = released->memory; info.fAlloc.fSize = requirements.size;
  info.fImageTiling = VK_IMAGE_TILING_OPTIMAL; info.fImageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  info.fFormat = VK_FORMAT_R16G16_SFLOAT; info.fImageUsageFlags = image_info.usage; info.fLevelCount = 1;
  info.fCurrentQueueFamily = family_;
  const VkImage target = released->image;
  auto image = SkImages::BorrowTextureFrom(context_, GrBackendTextures::MakeVk(int(push.size[0]), int(push.size[1]), info),
      kTopLeft_GrSurfaceOrigin, kR16G16_float_SkColorType, kOpaque_SkAlphaType, nullptr, release_image, released.release());
  if (!image) return {};

  VkCommandBufferBeginInfo begin{};
  begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  vkResetCommandBuffer(command_, 0);
  vkBeginCommandBuffer(command_, &begin);
  constexpr auto CS = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
  constexpr auto RW = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
  const auto bind = [&](ThicknessKernel kernel, bool suffix = false) {
    vkCmdBindPipeline(command_, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines_[suffix ? std::size_t(ThicknessKernel::count) : std::size_t(kernel)]);
  };
  vkCmdFillBuffer(command_, buffers_[4].buffer, 0, VK_WHOLE_SIZE, 0);
  vkCmdFillBuffer(command_, buffers_[6].buffer, 0, VK_WHOLE_SIZE, 0);
  barrier(CS, RW);
  vkCmdBindDescriptorSets(command_, VK_PIPELINE_BIND_POINT_COMPUTE, layout_, 0, 1, &set_, 0, nullptr);
  vkCmdPushConstants(command_, layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
  bind(ThicknessKernel::sweep); vkCmdDispatch(command_, 2 * n, 1, 1);
  bind(ThicknessKernel::winding_edges); vkCmdDispatch(command_, (n + 63) / 64, 1, 1);
  barrier(CS, RW);
  bind(ThicknessKernel::split); vkCmdDispatch(command_, (push.record_capacity + 63) / 64, 1, 1);
  bind(ThicknessKernel::winding_rows); vkCmdDispatch(command_, (push.size[1] + 63) / 64, 1, 1);
  barrier(CS, RW);
  bind(ThicknessKernel::scan); vkCmdDispatch(command_, 1, 1, 1);
  barrier(CS | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT, RW | VK_ACCESS_INDIRECT_COMMAND_READ_BIT);
  bind(ThicknessKernel::scatter); vkCmdDispatchIndirect(command_, buffers_[4].buffer, kDispatchWord * 4);
  barrier(CS, RW);
  bind(ThicknessKernel::batchmax); vkCmdDispatchIndirect(command_, buffers_[4].buffer, (kDispatchWord + 8) * 4);
  barrier(CS, RW);
  bind(ThicknessKernel::batchmax, true); vkCmdDispatch(command_, 1, 1, 1);
  barrier(CS, RW);
  bind(ThicknessKernel::gather); vkCmdDispatch(command_, (push.size[0] + 15) / 16, (push.size[1] + 15) / 16, 1);
  barrier(CS, RW);
  bind(ThicknessKernel::finish); vkCmdDispatch(command_, (push.size[0] + 15) / 16, (push.size[1] + 15) / 16, 1);
  barrier(VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
  VkImageMemoryBarrier to_transfer{};
  to_transfer.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
  to_transfer.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
  to_transfer.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED; to_transfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
  to_transfer.srcQueueFamilyIndex = to_transfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  to_transfer.image = target; to_transfer.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  vkCmdPipelineBarrier(command_, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr,
                       1, &to_transfer);
  VkBufferImageCopy copy{};
  copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  copy.imageExtent = image_info.extent;
  vkCmdCopyBufferToImage(command_, buffers_[8].buffer, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
  // Later submissions on this queue (Skia's draws) sample it after this barrier.
  VkImageMemoryBarrier to_read = to_transfer;
  to_read.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; to_read.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
  to_read.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; to_read.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  vkCmdPipelineBarrier(command_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &to_read);
  const VkBufferCopy counters{0, 0, 16};
  vkCmdCopyBuffer(command_, buffers_[4].buffer, readback_.buffer, 1, &counters);
  // On failure the returned image is dropped; Skia then releases it (nothing in flight).
  if (vkEndCommandBuffer(command_) != VK_SUCCESS) return {};
  VkSubmitInfo submit{};
  submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
  submit.commandBufferCount = 1; submit.pCommandBuffers = &command_;
  if (vkQueueSubmit(queue_, 1, &submit, fence_) != VK_SUCCESS) return {};
  pending_ = true;

  return image;
}
}  // namespace

std::shared_ptr<detail::ThicknessCompute> make_vulkan_thickness_compute(const SharedVulkanContext& context) {
  auto compute = std::make_shared<VulkanThicknessCompute>(context);
  if (!compute->valid()) return {};
  return compute;
}

}  // namespace vecto::renderer::linux_platform
