#pragma once
#include "vulkan_resources.hpp"
#include "canvas_bridge.hpp"
#include <backend/platforms/VulkanPlatform.h>
#include <array>
#include <atomic>
#include <mutex>
namespace filament {class Engine;}
namespace vecto::solid {struct ExternalArtwork;}
namespace vecto::renderer::gltf {
// One private producer device, one driver-owned queue, three bounded targets.
// The optional bridge exports to the UI device without lending the UI queue.
class FramePlatform final : public filament::backend::VulkanPlatform {
 public:
  FramePlatform(VkExtent2D,std::shared_ptr<CanvasBridge>,std::function<std::shared_ptr<void>(VkDeviceSize)>);
  void rebind(VkExtent2D,std::shared_ptr<CanvasBridge>);
  void prepare(); // Worker-side allocation/admission, before driver submission.
  void release_prepared();
  ExternalImageHandle prepare_artwork(filament::Engine&,std::shared_ptr<const solid::ExternalArtwork>,bool allow_signed=false);
  ExternalImageMetadata extractExternalImageMetadata(ExternalImageHandleRef) const override;
  ImageData createVkImageFromExternal(ExternalImageHandleRef,uint32_t,uint32_t) const override;
  Customization getCustomization() const noexcept override;
  SwapChainPtr createSwapChain(void*,uint64_t,VkExtent2D) override;
  SwapChainBundle getSwapChainBundle(SwapChainPtr) override;
  VkResult acquire(SwapChainPtr,ImageSyncData*) override;
  VkResult present(SwapChainPtr,uint32_t,VkSemaphore) override;
  bool hasResized(SwapChainPtr) override;
  bool isProtected(SwapChainPtr) override {return false;}
  VkResult recreate(SwapChainPtr) override;
  void destroy(SwapChainPtr) override;
  bool can_render();
  void request(uint64_t epoch) {requested_=epoch;}
  void submitted(uint64_t epoch) {submitted_=epoch;}
  uint64_t completed() const {return completed_;}
  bool pending() const;
 protected:
  VkDevice createVkDevice(VkDeviceCreateInfo const&) noexcept override;
  ExtensionSet getSwapchainInstanceExtensions() const override {return {};}
  SurfaceBundle createVkSurfaceKHR(void*,VkInstance,uint64_t) const noexcept override {return {};}
 private:
  struct Slot {Image color;VkSemaphore returned{};VkFence fence{};VkCommandBuffer commands{};bool acquired{},in_flight{},has_return{};};
  struct Ring final : filament::backend::Platform::SwapChain {std::array<Slot,3> slots;Image depth;VkCommandPool pool{};};
  struct Handle final : filament::backend::Platform::SwapChain {} handle_;
  std::unique_ptr<Ring> allocate(VkExtent2D,const std::shared_ptr<CanvasBridge>&);
  void release_ring();
  std::unique_ptr<Ring> replacement_;
  VkExtent2D replacement_extent_{};
  std::shared_ptr<CanvasBridge> replacement_bridge_;
  VkExtent2D extent_;
  std::shared_ptr<CanvasBridge> bridge_;
  std::function<std::shared_ptr<void>(VkDeviceSize)> reserve_;
  std::unique_ptr<Ring> ring_;
  std::mutex mutex_;
  std::atomic<uint64_t> requested_{},submitted_{},completed_{};
  uint32_t next_{};
};
}
