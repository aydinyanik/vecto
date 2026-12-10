#pragma once

#include "spectral_d3d12_pipelines.hpp"
#include "include/core/SkRefCnt.h"
#include "include/gpu/ganesh/d3d/GrD3DTypes.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

class SkImage;
class SkSurface;
namespace vecto::renderer::spectral {
inline constexpr std::size_t kMaximumSpectralDraws = 64;
inline constexpr std::uint64_t kSpectralScratchBudget = 256ULL * 1024 * 1024;
inline constexpr std::uint64_t kSpectralUploadBudget = 256ULL * 1024 * 1024;
struct D3D12SpectralBuffer final {
  Microsoft::WRL::ComPtr<ID3D12Resource> resource;
  std::uint64_t capacity{};
  std::byte* mapped{};
  D3D12_RESOURCE_STATES state{D3D12_RESOURCE_STATE_COMMON};
  ~D3D12SpectralBuffer();
  D3D12SpectralBuffer() = default;
  D3D12SpectralBuffer(const D3D12SpectralBuffer&) = delete;
  D3D12SpectralBuffer& operator=(const D3D12SpectralBuffer&) = delete;
  // Allocate once. Growing shared scratch creates a new retained generation.
  [[nodiscard]] bool allocate(ID3D12Device&, std::uint64_t bytes, bool upload);
};
struct D3D12SpectralScratch final {
  std::shared_ptr<D3D12SpectralBuffer> data, nodes, segments, tiles, connections;
};
struct D3D12SpectralSlot final {
  Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator;
  Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> commands;
  Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> texture_heap, target_heap;
  D3D12SpectralScratch scratch;
  // CPU-written upload contents are private until this draw's fence retires.
  std::unique_ptr<D3D12SpectralBuffer> upload;
  // Keep native resources AND their placed-heap allocations alive until the
  // native fence completes. No GrDirectContext is borrowed by retirement.
  GrD3DTextureResourceInfo input, output;
  std::uint64_t completion{};
  HANDLE completed_event{};
  std::size_t index{};
  D3D12SpectralSlot() = default;
  ~D3D12SpectralSlot();
  D3D12SpectralSlot(const D3D12SpectralSlot&) = delete;
  D3D12SpectralSlot& operator=(const D3D12SpectralSlot&) = delete;
};
struct D3D12SpectralState final {
  Microsoft::WRL::ComPtr<ID3D12Device> device;
  Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
  // Separate monotonically increasing fences prevent one queue from satisfying
  // a later value while the other queue is still using an earlier frame slot.
  Microsoft::WRL::ComPtr<ID3D12Fence> input_ready, finished;
  D3D12SpectralPipelines pipelines;
  // All draws use one native queue and reuse this device-local scratch. Slots
  // retain old allocation generations on growth, not separate full-sized rigs.
  D3D12SpectralScratch scratch;
  std::array<std::unique_ptr<D3D12SpectralSlot>, kMaximumSpectralDraws> slots;
  std::uint64_t input_value{}, finished_value{};
  PTP_WAIT retirement{};
  ~D3D12SpectralState();
};
class D3D12SpectralCache final {
public:
  D3D12SpectralCache();
  ~D3D12SpectralCache();
  D3D12SpectralCache(const D3D12SpectralCache&) = delete;
  D3D12SpectralCache& operator=(const D3D12SpectralCache&) = delete;
  [[nodiscard]] bool initialize(ID3D12Resource&);
  [[nodiscard]] D3D12SpectralSlot* acquire();
  // Borrows the cache state; valid until cache destruction, on the render thread.
  [[nodiscard]] D3D12SpectralState& state() noexcept { return *state_; }
  void retain(D3D12SpectralSlot&, const sk_sp<SkImage>&, SkSurface&);
  void fail() noexcept { failed_ = true; }
private:
  struct Images final { sk_sp<SkImage> input; sk_sp<SkSurface> output; };
  std::unique_ptr<D3D12SpectralState> state_;
  std::array<Images, kMaximumSpectralDraws> images_;
  bool attempted_{}, failed_{};
};
}
