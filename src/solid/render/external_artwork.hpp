#pragma once
// Artwork the presenter rendered on the GPU for a traced artwork plane, shared with the
// NVIDIA renderer through Vulkan external memory (no readback).
#include <array>
#include <atomic>
#include <cstddef>
#include <mutex>
#include <memory>

namespace vecto::solid {
// Exportable device memory holding one optimal-tiling RGBA16F image (untagged linear
// Rec.709, premultiplied), and a binary semaphore the presenter signals once the
// pixels are complete. The NVIDIA renderer imports both once per CanvasTexture,
// waits on the semaphore exactly once (the first import), converts the image into
// the texture layout (rendering space, mip chain) on its stream and releases the
// import. Owns its file descriptors; importers duplicate them.
struct ExternalArtwork final {
  int memory_fd{-1};
  std::size_t bytes{};
  bool dedicated{true};
  bool signed_prefix{};
  bool raw_data{}; // Field channels: no color transform, unassociation or clamping.
  std::shared_ptr<void> allocation; // Export reservation survives GPU and consumer retirement.
  int ready_fd{-1};
  unsigned width{}, height{};
  std::array<unsigned char,16> device_uuid{}; // The Vulkan device that owns the memory.
  // Set by the first importer: later imports (a new renderer) must not wait again.
  mutable std::atomic_bool waited{};
  // Serialize first readiness consumption and external queue ownership until each GPU copy completes.
  mutable std::mutex import_mutex;
  ExternalArtwork() = default;
  ExternalArtwork(const ExternalArtwork&) = delete;
  ExternalArtwork& operator=(const ExternalArtwork&) = delete;
  ~ExternalArtwork();
};
}
