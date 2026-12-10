#pragma once
#include <vulkan/vulkan_core.h>
#include <cstdint>
#include <functional>
#include <utility>
namespace vecto::renderer::linux_platform {
// Optional diagnostic: FIFO removes mailbox replacement ambiguity. Completion
// timestamps are observation times, not precise scanout or photon timestamps.
struct PresentationFeedbackStatus {
  std::uint64_t submitted{}, completed{};
  VkResult result{VK_NOT_READY};
};
class PresentationFeedback final {
 public:
  void observe_submissions(std::function<void(std::uint64_t)> observer) { observer_=std::move(observer); }
  void enable() noexcept { enabled_=true; }
  void invalidate() noexcept { swapchain_={}; wait_={}; status_.result=VK_NOT_READY; }
  bool enabled() const noexcept { return enabled_; }
  VkResult submit(VkDevice device,VkQueue queue,VkSwapchainKHR swapchain,
                  VkPresentInfoKHR info,bool supported);
  PresentationFeedbackStatus poll(VkDevice device,VkSwapchainKHR swapchain);
 private:
  std::function<void(std::uint64_t)> observer_;
  bool enabled_{};
  VkSwapchainKHR swapchain_{};
  PFN_vkWaitForPresentKHR wait_{};
  PresentationFeedbackStatus status_;
};
}
