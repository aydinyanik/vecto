#pragma once
#include "vulkan_resources.hpp"
#include "include/core/SkImage.h"
#include <memory>
namespace vecto::renderer::gltf {
// UI owns Ganesh/exporter; the private Filament driver owns imported handles.
// Retire on the UI only after driver destruction. No interactive pixel readback.
class CanvasBridge final {
 public:
  CanvasBridge(VkExtent2D,const std::function<std::shared_ptr<void>(VkDeviceSize)>&);
  ~CanvasBridge();
  void import(VkPhysicalDevice,VkDevice,uint32_t);
  void record(VkCommandBuffer,VkImage,unsigned);
  VkSemaphore released(unsigned) const;
  VkSemaphore ready(unsigned) const;
  void publish(unsigned,bool,uint64_t);
  bool pending(unsigned) const;
  void consume(uint64_t);
  void defer_to_retirement();
  void destroy_imports();
  bool imports_destroyed() const;
  void retire(bool wait=false);
  sk_sp<SkImage> image() const;
  uint64_t accepted_request() const;
 private:
  struct State;
  std::unique_ptr<State> state_;
};
}
