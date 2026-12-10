#include "particles_3d_sort.hpp"
#include "particles_3d_kaleidoscope.hpp"
#include <algorithm>
namespace vecto::renderer::particles3d {
bool record_depth_sort(Cache& cache,Slot& slot,const Push& draw,const std::shared_ptr<solid::RenderBudget>& budget) {
  // Kaleidoscope copies (8.10): every copy of every particle is a sorted element (handle).
  const auto count=slot.state->count*kaleidoscope_plan(*slot.state->frame).copies,blocks=(count+255)/256;
  slot.sort=std::make_unique<Buffer>();
  // sort.comp kHeader words: dispatch, key bit OR/AND, per-digit pass plan, bin totals;
  // four-bit digits (sort.comp kBits).
  constexpr VkDeviceSize header=384,plan=32;constexpr std::uint32_t digits=24,bins=16;
  if(!slot.sort->allocate(cache.gpu,(header+2*VkDeviceSize(count)+bins*VkDeviceSize(blocks))*4,false,budget,cache.pool(),slot.command))return false;
  VkDescriptorBufferInfo buffer{slot.sort->buffer,0,slot.sort->size};
  VkWriteDescriptorSet write{};write.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
  write.dstSet=slot.set;write.dstBinding=8;write.descriptorCount=1;
  write.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;write.pBufferInfo=&buffer;
  vkUpdateDescriptorSets(cache.gpu.device,1,&write,0,nullptr);
  VkMemoryBarrier memory{};memory.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER;
  memory.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;
  memory.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT|VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
  const auto barrier=[&]{vkCmdPipelineBarrier(slot.command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
      VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT|VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT,0,1,&memory,0,nullptr,0,nullptr);};
  // Key bit OR words and the identity order flag start clear and AND words set; the key
  // stage reduces into them.
  // After the reused-memory clear and any earlier reader of this buffer.
  VkMemoryBarrier fill=memory;fill.srcAccessMask|=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_TRANSFER_WRITE_BIT;
  fill.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
  vkCmdPipelineBarrier(slot.command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT|VK_PIPELINE_STAGE_TRANSFER_BIT,
      VK_PIPELINE_STAGE_TRANSFER_BIT,0,1,&fill,0,nullptr,0,nullptr);
  vkCmdFillBuffer(slot.command,slot.sort->buffer,20*4,3*4,0);
  vkCmdFillBuffer(slot.command,slot.sort->buffer,23*4,3*4,0xffffffffU);
  vkCmdFillBuffer(slot.command,slot.sort->buffer,26*4,4,0);
  fill.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;fill.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
  vkCmdPipelineBarrier(slot.command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&fill,0,nullptr,0,nullptr);
  vkCmdBindPipeline(slot.command,VK_PIPELINE_BIND_POINT_COMPUTE,cache.sort_pipeline);
  vkCmdBindDescriptorSets(slot.command,VK_PIPELINE_BIND_POINT_COMPUTE,cache.layout,0,1,&slot.set,0,nullptr);
  auto p=draw;p.look[2]=0;p.ids[3]=slot.table_ticks;p.ids[1]=count;
  const auto push=[&]{vkCmdPushConstants(slot.command,cache.layout,
      VK_SHADER_STAGE_COMPUTE_BIT|VK_SHADER_STAGE_VERTEX_BIT,0,sizeof(p),&p);};
  push();
  // At least one invocation publishes a zero indirect dispatch for an empty cloud.
  vkCmdDispatch(slot.command,std::max(1u,blocks),1,1);barrier();
  // Plan: digits every key shares get empty dispatches (a stable pass over them is the identity).
  p.look[2]=4;push();vkCmdDispatch(slot.command,1,1,1);barrier();
  // Per digit: histograms, one scan workgroup per bin, scatter.
  for(std::uint32_t digit=0;digit<digits;++digit) {
    p.ids[2]=digit;
    for(unsigned stage=1;stage<=3;++stage) {
      p.look[2]=float(stage);push();
      if(stage==2)vkCmdDispatch(slot.command,bins,1,1);
      else vkCmdDispatchIndirect(slot.command,slot.sort->buffer,(plan+4*digit)*4);
      barrier();
    }
  }
  memory.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
  vkCmdPipelineBarrier(slot.command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
      0,1,&memory,0,nullptr,0,nullptr);
  return true;
}
}
