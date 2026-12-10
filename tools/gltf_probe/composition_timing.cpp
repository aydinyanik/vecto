#include "composition_timing.hpp"
#include "gpu_resources.hpp"
#include "renderer/linux/linux_vulkan_context.hpp"
#include <array>
#include <vector>
namespace vecto::gltf_probe {
using namespace bluevk;
struct CompositionTiming::State {
  std::shared_ptr<renderer::linux_platform::SharedVulkanContext> context;
  VkQueryPool queries{};VkCommandPool commands{};
  struct Slot {VkCommandBuffer begin{},end{};VkFence fence{};bool active{};std::chrono::steady_clock::time_point issued;std::function<void(double,double)> callback;};
  std::array<Slot,64> slots;
  double period{};uint64_t mask{};
};
CompositionTiming::CompositionTiming(std::shared_ptr<renderer::linux_platform::SharedVulkanContext> context):state_(std::make_unique<State>()) {
  auto& s=*state_;s.context=std::move(context);const auto device=s.context->device;
  VkPhysicalDeviceProperties properties{};vkGetPhysicalDeviceProperties(s.context->physical,&properties);s.period=properties.limits.timestampPeriod;
  uint32_t count{};vkGetPhysicalDeviceQueueFamilyProperties(s.context->physical,&count,nullptr);std::vector<VkQueueFamilyProperties> families(count);
  vkGetPhysicalDeviceQueueFamilyProperties(s.context->physical,&count,families.data());const auto bits=families.at(s.context->family).timestampValidBits;
  require(bits>0 && s.period>0,"Composition queue timestamps unavailable");s.mask=bits==64?~uint64_t{}:(uint64_t{1}<<bits)-1;
  VkQueryPoolCreateInfo query{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};query.queryType=VK_QUERY_TYPE_TIMESTAMP;query.queryCount=128;
  checked(vkCreateQueryPool(device,&query,nullptr,&s.queries),"Create composition timestamp pool");
  VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};pool.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;pool.queueFamilyIndex=s.context->family;
  checked(vkCreateCommandPool(device,&pool,nullptr,&s.commands),"Create composition timing commands");
  for(auto& slot:s.slots) {
    std::array<VkCommandBuffer,2> buffers{};VkCommandBufferAllocateInfo allocation{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};allocation.commandPool=s.commands;allocation.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;allocation.commandBufferCount=2;
    checked(vkAllocateCommandBuffers(device,&allocation,buffers.data()),"Allocate composition timestamp commands");slot.begin=buffers[0];slot.end=buffers[1];
    VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};checked(vkCreateFence(device,&fence,nullptr,&slot.fence),"Create composition timing fence");
  }
}
CompositionTiming::~CompositionTiming() {
  auto& s=*state_;for(auto& slot:s.slots) {require(!slot.active,"Unretired composition timing slot");vkDestroyFence(s.context->device,slot.fence,nullptr);}
  vkDestroyCommandPool(s.context->device,s.commands,nullptr);vkDestroyQueryPool(s.context->device,s.queries,nullptr);
}
unsigned CompositionTiming::begin(std::chrono::steady_clock::time_point issued,std::function<void(double,double)> callback) {
  poll();auto& s=*state_;unsigned index{};while(index<s.slots.size() && s.slots[index].active)++index;require(index<s.slots.size(),"Composition timing ring saturated");
  auto& slot=s.slots[index];slot.active=true;slot.issued=issued;slot.callback=std::move(callback);
  checked(vkResetFences(s.context->device,1,&slot.fence),"Reset composition timing fence");
  checked(vkResetCommandBuffer(slot.begin,0),"Reset composition timestamp begin");VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  checked(vkBeginCommandBuffer(slot.begin,&begin),"Begin composition timestamp commands");vkCmdResetQueryPool(slot.begin,s.queries,index*2,2);
  vkCmdWriteTimestamp(slot.begin,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,s.queries,index*2);checked(vkEndCommandBuffer(slot.begin),"End composition timestamp begin");
  VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&slot.begin;
  checked(vkQueueSubmit(s.context->queue,1,&submit,VK_NULL_HANDLE),"Submit composition timestamp begin");return index;
}
void CompositionTiming::end(unsigned index) {
  auto& s=*state_;auto& slot=s.slots.at(index);checked(vkResetCommandBuffer(slot.end,0),"Reset composition timestamp end");
  VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  checked(vkBeginCommandBuffer(slot.end,&begin),"Begin composition timestamp end");vkCmdWriteTimestamp(slot.end,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,s.queries,index*2+1);
  checked(vkEndCommandBuffer(slot.end),"End composition timestamp commands");VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&slot.end;
  checked(vkQueueSubmit(s.context->queue,1,&submit,slot.fence),"Submit composition timestamp end");
}
void CompositionTiming::poll() {
  auto& s=*state_;for(unsigned index=0;index<s.slots.size();++index) {
    auto& slot=s.slots[index];if(!slot.active)continue;const auto status=vkGetFenceStatus(s.context->device,slot.fence);if(status==VK_NOT_READY)continue;checked(status,"Poll composition timestamp fence");
    std::array<uint64_t,4> values{};checked(vkGetQueryPoolResults(s.context->device,s.queries,index*2,2,sizeof(values),values.data(),2*sizeof(uint64_t),VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WITH_AVAILABILITY_BIT),"Read available composition timestamps");
    require(values[1] && values[3],"Completed composition timestamps not available");
    const double gpu=double((values[2]-values[0])&s.mask)*s.period/1000000;
    const double total=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-slot.issued).count();slot.callback(total,gpu);slot.callback={};slot.active=false;
  }
}
}
