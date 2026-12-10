#include "linux_acquire_timeout.hpp"

#if !defined(_WIN32)
#include <wayland-client.h>
#include <vulkan/vulkan.h>

#include <cstring>
#endif

namespace vecto::renderer::linux_platform {

#if !defined(_WIN32)
namespace {

constexpr std::uint64_t implicit_sync_acquire_ns = 2'000'000;
constexpr std::uint32_t nvidia_vendor_id = 0x10DE;

void note_explicit_sync_global(void* data, wl_registry*, std::uint32_t, const char* interface, std::uint32_t) {
  if (std::strcmp(interface, "wp_linux_drm_syncobj_manager_v1") == 0) *static_cast<bool*>(data) = true;
}

void ignore_global_removal(void*, wl_registry*, std::uint32_t) {}

const wl_registry_listener explicit_sync_listener{note_explicit_sync_global, ignore_global_removal};

// A failed query answers true, which leaves acquire unchanged.
bool compositor_offers_explicit_sync(wl_display* display) {
  wl_event_queue* queue = wl_display_create_queue(display);
  if (!queue) return true;
  auto* wrapper = static_cast<wl_display*>(wl_proxy_create_wrapper(display));
  if (!wrapper) {
    wl_event_queue_destroy(queue);
    return true;
  }
  wl_proxy_set_queue(reinterpret_cast<wl_proxy*>(wrapper), queue);
  wl_registry* registry = wl_display_get_registry(wrapper);
  wl_proxy_wrapper_destroy(wrapper);
  bool offered = false;
  wl_registry_add_listener(registry, &explicit_sync_listener, &offered);
  const bool answered = wl_display_roundtrip_queue(display, queue) >= 0;
  wl_registry_destroy(registry);
  wl_event_queue_destroy(queue);
  return offered || !answered;
}

}  // namespace
#endif

std::uint64_t minimum_acquire_timeout(VkPhysicalDevice_T* physical, const LinuxNativeCanvas& canvas) {
#if defined(_WIN32)
  (void)physical;
  (void)canvas;
  return 0;
#else
  if (!canvas.wayland()) return 0;
  VkPhysicalDeviceProperties properties{};
  vkGetPhysicalDeviceProperties(physical, &properties);
  if (properties.vendorID != nvidia_vendor_id) return 0;
  const bool explicit_sync = compositor_offers_explicit_sync(static_cast<wl_display*>(canvas.wayland_display));
  return explicit_sync ? 0 : implicit_sync_acquire_ns;
#endif
}

}  // namespace vecto::renderer::linux_platform
