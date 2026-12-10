// Disk cache playback (particles-3d.md 7.7, P3D-005): a baked record replaces the simulation.
// The record's state rows are read and decompressed into one staging copy on a worker, copied
// once into device-local rows, and drawn through the same compaction, sort and tile passes
// as a simulated state, with a table holding only the render records.
#include "particles_3d_vulkan.hpp"
#include "vecto/core/particles_3d_cache.hpp"
#include <algorithm>
#include <array>
#include <chrono>

namespace vecto::renderer::particles3d {
namespace {
CacheRecord stage_record(VulkanDevices gpu,const std::shared_ptr<solid::RenderBudget>& budget,
    const core::Particle3DCacheFile& file,std::uint32_t index) {
  CacheRecord record;
  const auto& entry=file.frames()[index];
  const auto& layout=file.layout();
  record.state_bytes=VkDeviceSize(layout.state_words)*entry.slot_count*sizeof(std::uint32_t);
  record.trail_bytes=VkDeviceSize(layout.trail_words)*entry.slot_count*sizeof(std::uint32_t);
  auto state=std::make_shared<State>();
  auto staging=std::make_unique<Buffer>();
  const auto total=record.state_bytes+record.trail_bytes;
  // Empty records (nothing born yet) still bind valid buffers.
  if(!state->channels.allocate(gpu,std::max<VkDeviceSize>(record.state_bytes,16),false,budget) ||
      (record.trail_bytes && !state->trails.allocate(gpu,record.trail_bytes,false,budget)) ||
      !staging->allocate(gpu,std::max<VkDeviceSize>(total,16),true,budget)) {
    record.diagnostic="The baked particle frame needs "+std::to_string(2*total)+
        " GPU bytes to upload. Reduce Maximum Particles and bake again.";
    return record;
  }
  void* mapped{};
  if(vkMapMemory(gpu.device,staging->memory,0,VK_WHOLE_SIZE,0,&mapped)!=VK_SUCCESS)return record;
  const bool read=file.read(index,std::span(static_cast<std::uint32_t*>(mapped),total/sizeof(std::uint32_t)));
  vkUnmapMemory(gpu.device,staging->memory);
  if(!read) {
    record.diagnostic="The particle disk cache could not be read. Bake the cache again.";
    return record;
  }
  // Used slot_count and the compaction dispatch over them (compact.comp reads words 0 and 4-6).
  const std::uint32_t blocks=(entry.slot_count+255)/256;
  const std::array<std::uint32_t,8> batches{entry.slot_count,0,0,0,blocks,1,1,0};
  if(!state->batches.allocate(gpu,sizeof(batches),true,budget) || !state->batches.write(batches.data(),sizeof(batches)))return record;
  state->count=entry.slot_count;
  state->cache_seconds=entry.state_seconds;
  record.state=std::move(state);
  record.staging=std::move(staging);
  record.ok=true;
  return record;
}
} // namespace

bool Cache::cache_record_staged(const core::Particle3DFrame& frame,bool wait) {
  if(!frame.cache || frame.cache->hidden || !frame.cache->file)return true;
  auto& entry=records_[frame.owner.handle()];
  const void* file=frame.cache->file.get();
  if(entry.ready && entry.file==file && entry.frame==frame.cache->frame)return true;
  if(entry.staging.valid() && (entry.staging_file!=file || entry.staging_frame!=frame.cache->frame)) {
    // Another frame is still staging: finish it before reading this one.
    if(!wait && entry.staging.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return false;
    entry.staging.wait();
    entry.staging={};
  }
  if(!entry.staging.valid()) {
    entry.staging_file=file;entry.staging_frame=frame.cache->frame;entry.staging_hold=frame.cache->file;
    entry.staging=std::async(std::launch::async,[gpu=gpu,budget=budget_,cache=frame.cache->file,index=frame.cache->frame] {
      return stage_record(gpu,budget,*cache,index);
    });
  }
  if(wait) {
    entry.staging.wait();
    return true;
  }
  return entry.staging.wait_for(std::chrono::seconds(0))==std::future_status::ready;
}

bool Cache::replay_cache(Slot& slot,const std::shared_ptr<const core::Particle3DFrame>& frame,std::string& diagnostic,bool& uploaded) {
  uploaded=false;
  const auto& replay=*frame->cache;
  const auto& layout=replay.file->layout();
  if(layout.state_words!=state_words(*frame) || layout.trail_words!=trail_words(*frame)) {
    diagnostic="The particle disk cache was baked with other particle data (Trails, Spin, Align or emitter modes changed). "
        "Bake the cache again or turn Use Cache off.";
    return false;
  }
  auto& entry=records_[frame->owner.handle()];
  const void* file=replay.file.get();
  if(!entry.ready || entry.file!=file || entry.frame!=replay.frame) {
    if(!entry.staging.valid() || entry.staging_file!=file || entry.staging_frame!=replay.frame) {
      (void)cache_record_staged(*frame,true);
    }
    auto staged=std::make_shared<CacheRecord>(entry.staging.get());
    entry.staging={};
    if(!staged->ok) {
      diagnostic=staged->diagnostic.empty()?"The particle disk cache could not be uploaded.":staged->diagnostic;
      return false;
    }
    // The first draw of a record copies it into its device-local rows; the slot keeps the
    // staging copy alive until the submission completes.
    const VkBufferCopy rows{0,0,staged->state_bytes};
    if(staged->state_bytes)vkCmdCopyBuffer(slot.command,staged->staging->buffer,staged->state->channels.buffer,1,&rows);
    if(staged->trail_bytes) {
      const VkBufferCopy trails{staged->state_bytes,0,staged->trail_bytes};
      vkCmdCopyBuffer(slot.command,staged->staging->buffer,staged->state->trails.buffer,1,&trails);
    }
    VkMemoryBarrier ready{};ready.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    ready.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;ready.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(slot.command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&ready,0,nullptr,0,nullptr);
    slot.scratch=std::move(staged->staging);
    entry.ready=std::move(staged);entry.file=file;entry.frame=replay.frame;entry.file_hold=replay.file;
    uploaded=true;
  }
  // The uploaded rows are only read from here on, so every draw of this record shares them;
  // only the CPU-side frame (camera, looks, cache time) is this draw's. Replayed states never
  // become history checkpoints (compatible_history).
  slot.state=entry.ready->state;
  slot.state->frame=frame;
  slot.previous.reset();slot.simulated_ticks=0;slot.table_ticks=0;
  // Render records only: table[0] points past itself.
  std::vector<std::uint32_t> table(1);
  if(!append_render_records(*frame,table,0,0,budget_->available(solid::RenderAllocation::staging))) {
    diagnostic="The particle render table does not fit the staging budget.";
    return false;
  }
  slot.forces=std::make_unique<Buffer>();
  if(!slot.forces->allocate(gpu,table.size()*sizeof(std::uint32_t),true,budget_,pool_) ||
      !slot.forces->write(table.data(),table.size()*sizeof(std::uint32_t)))return false;
  VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,14};
  VkDescriptorPoolCreateInfo pool{};pool.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  pool.maxSets=1;pool.poolSizeCount=1;pool.pPoolSizes=&size;
  if(!slot.descriptors && vkCreateDescriptorPool(gpu.device,&pool,nullptr,&slot.descriptors)!=VK_SUCCESS)return false;
  VkDescriptorSetAllocateInfo allocation{};allocation.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
  allocation.descriptorPool=slot.descriptors;allocation.descriptorSetCount=1;allocation.pSetLayouts=&bindings;
  if(vkAllocateDescriptorSets(gpu.device,&allocation,&slot.set)!=VK_SUCCESS)return false;
  // The simulation's bindings, with the record's rows in every state slot; binding 8 belongs
  // to the depth sort and binding 4 to the compaction recorded after this.
  const auto& rows=slot.state->channels;
  const auto& trails=slot.state->trails.buffer?slot.state->trails:rows;
  const std::array<VkDescriptorBufferInfo,12> buffers{{
      {rows.buffer,0,rows.size},{rows.buffer,0,rows.size},{slot.forces->buffer,0,slot.forces->size},{rows.buffer,0,rows.size},
      {rows.buffer,0,rows.size},{rows.buffer,0,rows.size},{rows.buffer,0,rows.size},
      {slot.state->batches.buffer,0,slot.state->batches.size},{trails.buffer,0,trails.size},{rows.buffer,0,rows.size},
      {rows.buffer,0,rows.size},{rows.buffer,0,rows.size}}};
  std::array<VkWriteDescriptorSet,12> writes{};
  for(std::uint32_t i=0;i<writes.size();++i) {
    auto& write=writes[i];write.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet=slot.set;write.dstBinding=i<8?i:i+1;write.descriptorCount=1;
    write.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;write.pBufferInfo=&buffers[i];
  }
  vkUpdateDescriptorSets(gpu.device,std::uint32_t(writes.size()),writes.data(),0,nullptr);
  if(slot.timing) {
    vkCmdResetQueryPool(slot.command,slot.timing,0,3);
    vkCmdWriteTimestamp(slot.command,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,slot.timing,0);
    vkCmdWriteTimestamp(slot.command,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,slot.timing,1);
  }
  return true;
}

void Cache::discard_cache_record(std::uint64_t owner) {
  const auto found=records_.find(owner);
  if(found==records_.end())return;
  found->second.ready.reset();found->second.file=nullptr;found->second.frame=UINT32_MAX;
}
} // namespace vecto::renderer::particles3d
