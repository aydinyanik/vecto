#include "particles_3d_state.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstring>

namespace vecto::renderer::particles3d {
namespace {
constexpr std::size_t kPooledBuffers=64;
}
BufferPool::~BufferPool() {close();}
VkDeviceSize BufferPool::capacity_for(VkDeviceSize bytes) {
  constexpr VkDeviceSize page=64ULL<<10;
  if(bytes<=page)return page;
  const auto step=std::bit_floor(bytes)/8;
  return (bytes+step-1)/step*step;
}
bool supports_ballots(VulkanDevices gpu) {
  VkPhysicalDeviceSubgroupProperties subgroup{};subgroup.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES;
  VkPhysicalDeviceProperties2 properties{};properties.sType=VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;properties.pNext=&subgroup;
  vkGetPhysicalDeviceProperties2(gpu.physical,&properties);
  constexpr VkSubgroupFeatureFlags needed=VK_SUBGROUP_FEATURE_BASIC_BIT|VK_SUBGROUP_FEATURE_BALLOT_BIT;
  return (subgroup.supportedStages&VK_SHADER_STAGE_COMPUTE_BIT) && (subgroup.supportedOperations&needed)==needed;
}
std::optional<BufferPool::Entry> BufferPool::take(VkDeviceSize capacity,bool upload) {
  std::lock_guard lock(mutex_);
  // Best fit up to half again as large: large scratch sizes change every frame.
  auto found=entries_.end();
  for(auto it=entries_.begin();it!=entries_.end();++it)
    if(it->upload==upload && it->capacity>=capacity && it->capacity<=capacity+capacity/2 &&
        (found==entries_.end() || it->capacity<found->capacity))found=it;
  if(found==entries_.end())return std::nullopt;
  auto entry=*found;entries_.erase(found);bytes_-=std::size_t(entry.bytes);
  return entry;
}
void BufferPool::give(Entry entry) {
  // At most 64 retained entries plus this return can need destruction.
  std::array<Entry, kPooledBuffers + 1> evicted{};
  std::size_t evicted_count = 0;
  {
    std::lock_guard lock(mutex_);
    bool keep = !closed_ && entry.bytes <= limit_;
    if (keep) {
      try {
        entries_.push_back(entry);
      } catch (...) {
        // Pooling is optional; a failed append leaves ownership with this call.
        keep = false;
      }
    }
    if (!keep) {
      evicted[evicted_count++] = entry;
    } else {
      bytes_ += std::size_t(entry.bytes);
      // The least recently released buffers go first.
      while (bytes_ > limit_ || entries_.size() > kPooledBuffers) {
        evicted[evicted_count++] = entries_.front();
        bytes_ -= std::size_t(entries_.front().bytes);
        entries_.erase(entries_.begin());
      }
    }
  }
  for (std::size_t i = 0; i < evicted_count; ++i) destroy(evicted[i]);
}
void BufferPool::close() {
  std::vector<Entry> entries;
  {std::lock_guard lock(mutex_);closed_=true;entries.swap(entries_);bytes_=0;}
  for(const auto& entry:entries)destroy(entry);
}
void BufferPool::clear() {
  std::vector<Entry> entries;
  {std::lock_guard lock(mutex_);entries.swap(entries_);bytes_=0;}
  for(const auto& entry:entries)destroy(entry);
}
void BufferPool::destroy(const Entry& entry) const {
  vkDestroyBuffer(device_,entry.buffer,nullptr);vkFreeMemory(device_,entry.memory,nullptr);
}
Buffer::~Buffer() {
  if(pool && buffer && memory) {
    pool->give({buffer,memory,capacity,reservation?VkDeviceSize(reservation->bytes):capacity,upload});return;
  }
  if(buffer)vkDestroyBuffer(device,buffer,nullptr);
  if(memory)vkFreeMemory(device,memory,nullptr);
}
bool Buffer::allocate(VulkanDevices gpu,VkDeviceSize bytes,bool host,
    const std::shared_ptr<solid::RenderBudget>& budget,std::shared_ptr<BufferPool> recycler,VkCommandBuffer zero) {
  device=gpu.device;size=std::max<VkDeviceSize>(bytes,4);upload=host;
  VkPhysicalDeviceProperties limits{};vkGetPhysicalDeviceProperties(gpu.physical,&limits);
  if(size>limits.limits.maxStorageBufferRange)return false;
  const auto kind=upload?solid::RenderAllocation::staging:solid::RenderAllocation::bodies;
  capacity=recycler?std::min<VkDeviceSize>(BufferPool::capacity_for(size),limits.limits.maxStorageBufferRange):size;
  if(recycler)if(auto entry=recycler->take(capacity,upload)) {
    try {reservation=budget->reserve(kind,std::size_t(entry->bytes));}
    catch(const solid::RenderBudgetExceeded&) {recycler->give(*entry);return false;}
    buffer=entry->buffer;memory=entry->memory;pool=std::move(recycler);
    // Reused memory holds an earlier submission's data; fresh allocations do not.
    if(zero && upload) {
      void* target{};if(vkMapMemory(device,memory,0,VK_WHOLE_SIZE,0,&target)!=VK_SUCCESS)return false;
      std::memset(target,0,std::size_t(capacity));vkUnmapMemory(device,memory);
    } else if(zero) {
      vkCmdFillBuffer(zero,buffer,0,VK_WHOLE_SIZE,0);
      VkMemoryBarrier barrier{};barrier.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER;barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
      barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT|VK_ACCESS_INDIRECT_COMMAND_READ_BIT|
          VK_ACCESS_TRANSFER_READ_BIT|VK_ACCESS_TRANSFER_WRITE_BIT|VK_ACCESS_HOST_READ_BIT;
      vkCmdPipelineBarrier(zero,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT|VK_PIPELINE_STAGE_HOST_BIT,
          0,1,&barrier,0,nullptr,0,nullptr);
    }
    return true;
  }
  VkBufferCreateInfo info{};info.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  info.size=capacity;info.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT|VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
  if(vkCreateBuffer(device,&info,nullptr,&buffer)!=VK_SUCCESS)return false;
  VkMemoryRequirements requirements{};vkGetBufferMemoryRequirements(device,buffer,&requirements);
  try {reservation=budget->reserve(kind,std::size_t(requirements.size));}
  catch(const solid::RenderBudgetExceeded&) {return false;}
  VkPhysicalDeviceMemoryProperties properties{};vkGetPhysicalDeviceMemoryProperties(gpu.physical,&properties);
  const VkMemoryPropertyFlags flags=upload?VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT:
      VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
  std::uint32_t type=properties.memoryTypeCount;
  for(std::uint32_t i=0;i<properties.memoryTypeCount;++i)
    if((requirements.memoryTypeBits&(1U<<i)) && (properties.memoryTypes[i].propertyFlags&flags)==flags) {type=i;break;}
  if(type==properties.memoryTypeCount)return false;
  VkMemoryAllocateInfo allocation{};allocation.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  allocation.allocationSize=requirements.size;allocation.memoryTypeIndex=type;
  if(vkAllocateMemory(device,&allocation,nullptr,&memory)!=VK_SUCCESS || vkBindBufferMemory(device,buffer,memory,0)!=VK_SUCCESS)
    return false;
  pool=std::move(recycler);return true;
}
bool Buffer::write(const void* source,std::size_t bytes) {
  if(bytes>size)return false;
  void* target{};if(vkMapMemory(device,memory,0,size,0,&target)!=VK_SUCCESS)return false;
  std::memcpy(target,source,bytes);vkUnmapMemory(device,memory);return true;
}
bool compatible_emission_prefix(const core::Particle3DFrame& frame,const core::Particle3DFrame& before,
    std::uint32_t emitted_ticks) {
  if(before.owner!=frame.owner || before.artboard!=frame.artboard || before.origin!=frame.origin ||
      before.simulation_start!=frame.simulation_start || before.emitters!=frame.emitters || before.groups!=frame.groups ||
      before.oriented!=frame.oriented || before.events!=frame.events || before.grid_flow!=frame.grid_flow || before.avoid!=frame.avoid || before.form!=frame.form || before.travel!=frame.travel || before.splat_births!=frame.splat_births || before.trails.size()!=frame.trails.size())return false;
  // Histories from one retained prefix share chunks; those compare without reading.
  const auto ticks=std::min<std::size_t>(emitted_ticks,before.force_ticks.size());
  // Trail recording: layout, membership and the Length and Points of every emitted tick.
  for(std::size_t t=0;t<frame.trails.size();++t) {
    const auto& a=frame.trails[t];const auto& b=before.trails[t];
    if(a.id!=b.id || a.ring!=b.ring || a.populations!=b.populations)return false;
    if(a.ticks.size()==1 && b.ticks.size()==1) {if(a.ticks[0]!=b.ticks[0])return false;continue;}
    for(std::size_t tick=0;tick<std::max<std::size_t>(ticks,1);++tick)if(a.at(tick)!=b.at(tick))return false;
  }
  if(!prefix_equal(before.force_ticks,frame.force_ticks,ticks))return false;
  std::size_t rows{};
  for(std::size_t high=before.runs.size();rows<high;) {
    const auto middle=(rows+high)/2;
    if(before.runs[middle].tick<emitted_ticks)rows=middle+1;else high=middle;
  }
  const auto same_run=[](const core::Particle3DRun& run,const core::Particle3DRun& old) {
    return run.tick==old.tick && run.increment==old.increment && run.emitter==old.emitter && run.seed==old.seed &&
        run.group==old.group && run.shape==old.shape && run.emit_from==old.emit_from && run.radius==old.radius &&
        run.width==old.width && run.height==old.height && run.depth==old.depth && run.direction==old.direction &&
        run.spread==old.spread && run.speed_variation==old.speed_variation && run.lifetime_variation==old.lifetime_variation &&
        run.inherit_velocity==old.inherit_velocity && run.rotation_variation==old.rotation_variation && run.speed==old.speed && run.lifetime==old.lifetime &&
        run.interval==old.interval && run.start==old.start && run.artboard_from_emitter==old.artboard_from_emitter &&
        (run.motion==old.motion || (run.motion && old.motion && *run.motion==*old.motion)) &&
        (run.source==old.source || (run.source && old.source && *run.source==*old.source)) &&
        (run.pose()==old.pose() || (run.pose() && old.pose() && *run.pose()==*old.pose())) &&
        (run.events()==old.events() || (run.events() && old.events() && *run.events()==*old.events())) &&
        (run.branching()==old.branching() || (run.branching() && old.branching() && *run.branching()==*old.branching()));
  };
  if(!prefix_equal(frame.runs,before.runs,rows,same_run))return false;
  return rows==frame.runs.size() || frame.runs[rows].tick>=emitted_ticks;
}
bool compatible_history(const core::Particle3DFrame& frame,const State& state) {
  // Disk cache records (7.7) are drawn, never continued, and replayed frames never simulate.
  if(frame.cache || state.frame->cache)return false;
  const auto emitted=frame.force_ticks.empty() && !frame.runs.empty()?1U:std::uint32_t(frame.force_ticks.size());
  return state.frame->capacity<=frame.capacity && state.frame->seconds<=frame.seconds &&
      state.tick<=frame.completed_ticks && state.emitted_ticks<=emitted &&
      compatible_emission_prefix(frame,*state.frame,state.emitted_ticks);
}
}
