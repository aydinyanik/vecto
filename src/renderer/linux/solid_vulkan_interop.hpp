#pragma once
// Vulkan side of the 3D path tracer's GPU interop: RGBA16F images and binary
// semaphores on the shared canvas device, exported as opaque file descriptors that
// CUDA imports. No pixels cross the PCIe bus in either direction.
#include "include/core/SkRefCnt.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class SkCanvas;
class SkImage;
namespace vecto::renderer::linux_platform {
class SharedVulkanContext;

// Fresh duplicates of exported handles; the receiver owns (and must close) them.
struct ExportedImage final {
  int memory_fd{-1};
  std::size_t bytes{};
  bool dedicated{true};
  unsigned width{}, height{};
  std::shared_ptr<void> allocation{}; // Also pinned by imported presentation handles.
};
// The Vulkan device's UUID, matched against the CUDA device (VkPhysicalDeviceIDProperties).
[[nodiscard]] std::optional<std::array<unsigned char,16>> shared_device_uuid();
// True when the shared canvas device exports memory and semaphores as file descriptors.
[[nodiscard]] bool external_interop_available();

// Artwork rendered for the tracer: a fresh exportable image Skia draws once, released
// to the external owner with `ready` signalled after the draw. Skia frees the image
// when its GPU work is complete; the importer keeps the memory alive through its fd.
struct ExportedArtwork final {
  ExportedImage image;
  int ready_fd{-1};
};
// Draws `draw` into a new width x height RGBA16F image (untagged, premultiplied,
// cleared to transparent) and submits without waiting. UI thread.
[[nodiscard]] std::optional<ExportedArtwork> render_exported_artwork(
    unsigned width, unsigned height, const std::function<void(SkCanvas&)>& draw, std::string& error,
    const std::function<std::shared_ptr<void>(std::size_t)>& admission = {});

// Ring of three presentation images CUDA writes and Ganesh samples. Per slot, CUDA
// signals `ready` once after writing and Vulkan waits for it exactly once before
// sampling; Vulkan signals `released` once when it stops sampling and CUDA waits for
// it exactly once before writing again. Creation leaves every slot released.
// Destruction never waits on the CPU: the images and semaphores are freed by a Skia
// finished callback once the queue has completed every submission that used them.
class SolidPresentRing final {
 public:
  static constexpr unsigned kSlots = 3;
  struct ExportedSlot final {
    ExportedImage image;
    int ready_fd{-1}, released_fd{-1};
  };
  [[nodiscard]] static std::unique_ptr<SolidPresentRing> create(unsigned width, unsigned height, std::string& error,
      const std::function<std::shared_ptr<void>(std::size_t)>& admission = {});
  ~SolidPresentRing();
  SolidPresentRing(const SolidPresentRing&) = delete;
  SolidPresentRing& operator=(const SolidPresentRing&) = delete;
  [[nodiscard]] unsigned width() const noexcept;
  [[nodiscard]] unsigned height() const noexcept;
  [[nodiscard]] std::optional<ExportedSlot> export_slot(unsigned slot) const;
  [[nodiscard]] const sk_sp<SkImage>& image(unsigned slot) const noexcept;
  // The next Ganesh submission waits for the slot's `ready` semaphore.
  [[nodiscard]] bool wait_ready(unsigned slot);
  // Returns the slot to the external owner and signals its `released` semaphore.
  [[nodiscard]] bool release(unsigned slot);
  // Retires the ring: the next submission waits for `ready` of the slots CUDA wrote
  // but Vulkan never consumed, and the ring's resources are freed once that submission
  // (and so every earlier one) completed. The destructor retires with no waits.
  void retire(const std::vector<unsigned>& written) noexcept;

 private:
  struct Impl;
  explicit SolidPresentRing(std::unique_ptr<Impl>);
  std::unique_ptr<Impl> impl_;
};
}
