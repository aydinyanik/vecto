#include "particles_3d_compact.hpp"
#include "particles_3d_vulkan.hpp"
#include "particles_3d_kaleidoscope.hpp"
namespace vecto::renderer::particles3d {
void collect_live_counter(Slot& slot) {
  if(!slot.count_snapshot || slot.count_snapshot->count || slot.count_snapshot->failed)return;
  void* data{};
  if(vkMapMemory(slot.counter->device,slot.counter->memory,0,20,0,&data)!=VK_SUCCESS) {
    slot.count_snapshot->failed=true;return;
  }
  slot.count_snapshot->count=static_cast<const std::uint32_t*>(data)[1];
  slot.count_snapshot->capacity_exhausted=static_cast<const std::uint32_t*>(data)[4]!=0;
  vkUnmapMemory(slot.counter->device,slot.counter->memory);
}
bool record_live_compaction(VulkanDevices gpu,VkPipelineLayout layout,VkPipeline pipeline,Slot& slot,
    const std::shared_ptr<solid::RenderBudget>& budget,const std::shared_ptr<BufferPool>& pool,bool counter_snapshot) {
  const auto count=slot.state->count,blocks=(count+255)/256;
  // The depth sort expands the live list into every Kaleidoscope copy (8.10, sort.comp).
  const auto copies=kaleidoscope_plan(*slot.state->frame).copies;
  slot.live=std::make_unique<Buffer>();
  if(!slot.live->allocate(gpu,(VkDeviceSize(count)*copies+blocks+4)*4,false,budget,pool,slot.command))return false;
  if(counter_snapshot) {
    slot.counter=std::make_unique<Buffer>();
    if(!slot.counter->allocate(gpu,20,true,budget,pool,slot.command))return false;
    slot.count_snapshot=std::make_shared<CounterSnapshot>();
  }
  VkDescriptorBufferInfo buffer{slot.live->buffer,0,slot.live->size};
  VkWriteDescriptorSet write{};write.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
  write.dstSet=slot.set;write.dstBinding=4;write.descriptorCount=1;
  write.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;write.pBufferInfo=&buffer;
  vkUpdateDescriptorSets(gpu.device,1,&write,0,nullptr);
  VkMemoryBarrier memory{};memory.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER;
  memory.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;
  memory.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
  const auto barrier=[&] {
    vkCmdPipelineBarrier(slot.command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        0,1,&memory,0,nullptr,0,nullptr);
  };
  barrier();vkCmdBindPipeline(slot.command,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline);
  vkCmdBindDescriptorSets(slot.command,VK_PIPELINE_BIND_POINT_COMPUTE,layout,0,1,&slot.set,0,nullptr);
  Push p;p.emission[0]=float(slot.state->frame->seconds);p.ids={slot.state->count,count,0,16777216U};
  const auto compact=[&] {
  for(std::uint32_t pass=0;pass<3;++pass) {
    if(pass!=1 && !blocks)continue;
    p.ids[2]=pass;
    vkCmdPushConstants(slot.command,layout,VK_SHADER_STAGE_COMPUTE_BIT|VK_SHADER_STAGE_VERTEX_BIT,0,sizeof(p),&p);
    if(pass==1)vkCmdDispatch(slot.command,1,1,1);
    else vkCmdDispatchIndirect(slot.command,slot.state->batches.buffer,16);
    barrier();
  }
  };
  // Dead slots whose trails remain are drawn but never counted.
  const bool trails=!slot.state->frame->trails.empty();
  if(!counter_snapshot){p.ids[3]=slot.state->preview_threshold;p.look[0]=trails?1.f:0.f;}
  compact();
  memory.dstAccessMask=VK_ACCESS_INDIRECT_COMMAND_READ_BIT|VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_TRANSFER_READ_BIT;
  vkCmdPipelineBarrier(slot.command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
      VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT|VK_PIPELINE_STAGE_VERTEX_SHADER_BIT|VK_PIPELINE_STAGE_TRANSFER_BIT,
      0,1,&memory,0,nullptr,0,nullptr);
  if(counter_snapshot) {
    VkBufferCopy copy{0,0,16};vkCmdCopyBuffer(slot.command,slot.live->buffer,slot.counter->buffer,1,&copy);
    copy={4,16,4};vkCmdCopyBuffer(slot.command,slot.state->batches.buffer,slot.counter->buffer,1,&copy);
    memory.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;memory.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(slot.command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,
        0,1,&memory,0,nullptr,0,nullptr);
  }
  if(counter_snapshot && (slot.state->preview_threshold!=16777216U || trails)) {
    // Complete the full-count copy before overwriting live indices for display.
    memory.srcAccessMask=VK_ACCESS_TRANSFER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
    memory.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(slot.command,VK_PIPELINE_STAGE_TRANSFER_BIT|VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&memory,0,nullptr,0,nullptr);
    memory.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;p.ids[3]=slot.state->preview_threshold;p.look[0]=trails?1.f:0.f;compact();
    memory.dstAccessMask=VK_ACCESS_INDIRECT_COMMAND_READ_BIT|VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(slot.command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT|VK_PIPELINE_STAGE_VERTEX_SHADER_BIT|VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        0,1,&memory,0,nullptr,0,nullptr);
  }
  return true;
}
}
