#include "linux_presentation_feedback.hpp"
namespace vecto::renderer::linux_platform {
VkResult PresentationFeedback::submit(VkDevice device,VkQueue queue,VkSwapchainKHR swapchain,
                                      VkPresentInfoKHR info,bool supported) {
  if (!enabled_) return vkQueuePresentKHR(queue,&info);
  if (!supported) return VK_ERROR_FEATURE_NOT_PRESENT;
  if (swapchain_!=swapchain) {
    swapchain_=swapchain;
    status_.completed=status_.submitted;
    wait_=reinterpret_cast<PFN_vkWaitForPresentKHR>(vkGetDeviceProcAddr(device,"vkWaitForPresentKHR"));
  }
  if (!wait_) return VK_ERROR_EXTENSION_NOT_PRESENT;
  const auto id=status_.submitted+1;
  VkPresentIdKHR identity{};
  identity.sType=VK_STRUCTURE_TYPE_PRESENT_ID_KHR;
  identity.pNext=info.pNext; identity.swapchainCount=1; identity.pPresentIds=&id; info.pNext=&identity;
  const auto result=vkQueuePresentKHR(queue,&info);
  if (result==VK_SUCCESS || result==VK_SUBOPTIMAL_KHR) { status_.submitted=id; if(observer_)observer_(id); }
  status_.result=result;
  return result;
}
PresentationFeedbackStatus PresentationFeedback::poll(VkDevice device,VkSwapchainKHR swapchain) {
  if (!enabled_ || !wait_) return status_;
  // Never query a retired/destroyed swapchain after resize or shutdown.
  if (swapchain!=swapchain_) return {};
  while (status_.completed<status_.submitted) {
    status_.result=wait_(device,swapchain,status_.completed+1,0);
    if (status_.result!=VK_SUCCESS) break;
    ++status_.completed;
  }
  return status_;
}
}
