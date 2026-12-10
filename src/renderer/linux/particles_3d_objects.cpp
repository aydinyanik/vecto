#include "particles_3d_objects.hpp"

#include "particles_3d_shadows.hpp"
#include "solid/render/render_budget.hpp"

#include <algorithm>
#include <array>

namespace vecto::renderer::particles3d {

ObjectReadback::~ObjectReadback() {
  if (!fence) return;
  // The submission may still write the records: its fence is never destroyed while in use.
  (void)vkWaitForFences(device, 1, &fence, VK_TRUE, UINT64_MAX);
  vkDestroyFence(device, fence, nullptr);
}

std::shared_ptr<Buffer> allocate_object_records(const VulkanDevices& gpu, VkDeviceSize bytes,
                                                const std::shared_ptr<solid::RenderBudget>& budget) {
  VkPhysicalDeviceProperties limits{};
  vkGetPhysicalDeviceProperties(gpu.physical, &limits);
  if (bytes > limits.limits.maxStorageBufferRange) return nullptr;
  auto result = std::make_shared<Buffer>();
  result->device = gpu.device;
  result->size = bytes;
  result->capacity = bytes;
  result->upload = true;

  VkBufferCreateInfo info{};
  info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  info.size = bytes;
  info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  if (vkCreateBuffer(gpu.device, &info, nullptr, &result->buffer) != VK_SUCCESS) return nullptr;
  VkMemoryRequirements requirements{};
  vkGetBufferMemoryRequirements(gpu.device, result->buffer, &requirements);
  try {
    result->reservation = budget->reserve(solid::RenderAllocation::staging, std::size_t(requirements.size));
  } catch (const solid::RenderBudgetExceeded&) {
    return nullptr;
  }

  VkPhysicalDeviceMemoryProperties properties{};
  vkGetPhysicalDeviceMemoryProperties(gpu.physical, &properties);
  const VkMemoryPropertyFlags visible = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  const auto find = [&](VkMemoryPropertyFlags flags) {
    for (std::uint32_t type = 0; type < properties.memoryTypeCount; ++type) {
      const bool allowed = (requirements.memoryTypeBits & (1U << type)) != 0;
      if (allowed && (properties.memoryTypes[type].propertyFlags & flags) == flags) return type;
    }
    return properties.memoryTypeCount;
  };
  auto type = find(visible | VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
  if (type == properties.memoryTypeCount) type = find(visible);
  if (type == properties.memoryTypeCount) return nullptr;

  VkMemoryAllocateInfo allocation{};
  allocation.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  allocation.allocationSize = requirements.size;
  allocation.memoryTypeIndex = type;
  if (vkAllocateMemory(gpu.device, &allocation, nullptr, &result->memory) != VK_SUCCESS) return nullptr;
  if (vkBindBufferMemory(gpu.device, result->buffer, result->memory, 0) != VK_SUCCESS) return nullptr;
  return result;
}

bool Cache::record_object_export(Slot& slot, const ParticleShadowCaster& source, const ObjectReadback& readback,
                                 std::string& diagnostic) {
  if (!source.slot || !source.slot->state || !source.slot->forces || !readback.records) {
    diagnostic = "The 3D particle state is not available for the path tracer.";
    return false;
  }
  const auto& state = source.slot->state->channels;
  const auto& table = *source.slot->forces;
  const auto& records = *readback.records;
  const VkDeviceSize header_bytes = readback.record_words * sizeof(std::uint32_t);

  if (!slot.particle_shadow_descriptors) {
    VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 3 * kMaximumParticleShadowCasters};
    VkDescriptorPoolCreateInfo pool{};
    pool.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool.maxSets = kMaximumParticleShadowCasters;
    pool.poolSizeCount = 1;
    pool.pPoolSizes = &size;
    if (vkCreateDescriptorPool(gpu.device, &pool, nullptr, &slot.particle_shadow_descriptors) != VK_SUCCESS) {
      diagnostic = "The 3D particle export could not allocate its GPU bindings.";
      return false;
    }
  }
  // The system's state (1), its table (2) and the records (3).
  VkDescriptorSet set{};
  VkDescriptorSetAllocateInfo allocation{};
  allocation.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
  allocation.descriptorPool = slot.particle_shadow_descriptors;
  allocation.descriptorSetCount = 1;
  allocation.pSetLayouts = &bindings;
  if (vkAllocateDescriptorSets(gpu.device, &allocation, &set) != VK_SUCCESS) {
    diagnostic = "The 3D particle export could not allocate its GPU bindings.";
    return false;
  }
  const std::array<VkDescriptorBufferInfo, 3> buffers{
      {{state.buffer, 0, state.size}, {table.buffer, 0, table.size}, {records.buffer, 0, records.size}}};
  std::array<VkWriteDescriptorSet, 3> writes{};
  for (std::uint32_t i = 0; i < writes.size(); ++i) {
    auto& write = writes[i];
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = set;
    write.dstBinding = i + 1;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    write.pBufferInfo = &buffers[i];
  }
  vkUpdateDescriptorSets(gpu.device, std::uint32_t(writes.size()), writes.data(), 0, nullptr);

  const auto command = slot.command;
  const auto barrier = [&](VkAccessFlags from_access, VkPipelineStageFlags from, VkAccessFlags to_access,
                           VkPipelineStageFlags to) {
    VkMemoryBarrier memory{};
    memory.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    memory.srcAccessMask = from_access;
    memory.dstAccessMask = to_access;
    vkCmdPipelineBarrier(command, from, to, 0, 1, &memory, 0, nullptr, 0, nullptr);
  };
  // The system's simulation was submitted before this: its state and table are written.
  barrier(VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT,
          VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
          VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT,
          VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
  // The header's count starts at zero; every record below it is written before it is read.
  vkCmdFillBuffer(command, records.buffer, 0, header_bytes, 0);
  barrier(VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
          VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);

  SimulationPush push{};
  push.emission = {float(source.frame->seconds), float(source.state_seconds), 0, 0};
  push.ids = {source.slot->state->count, 0, 0, source.slot->table_ticks};
  push.slots = {readback.capacity, readback.record_words, readback.every ? 1U : 0U, 0};
  vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_COMPUTE, object_export_pipeline);
  vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, nullptr);
  vkCmdPushConstants(command, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(push), &push);
  // At most 65535 groups per dimension: rows of 65535 groups.
  const auto groups = (std::uint64_t(source.slot->state->count) + 255) / 256;
  if (groups) {
    vkCmdDispatch(command, static_cast<std::uint32_t>(std::min<std::uint64_t>(groups, 65535)),
                  static_cast<std::uint32_t>((groups + 65534) / 65535), 1);
  }
  barrier(VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_HOST_READ_BIT,
          VK_PIPELINE_STAGE_HOST_BIT);
  // The records outlive the slot's submission with the readback; the slot keeps them until then.
  slot.solid_shadow_inputs.push_back(readback.records);
  return true;
}

}  // namespace vecto::renderer::particles3d
