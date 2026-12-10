#include "spectral_d3d12_resources.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkSurface.h"

#include <algorithm>
#include <bit>
#include <limits>
#include <utility>

namespace vecto::renderer::spectral {
namespace {
void CALLBACK retire(PTP_CALLBACK_INSTANCE, void* owned, PTP_WAIT, TP_WAIT_RESULT) {
  // Only native objects and ref-counted D3D allocations cross this boundary;
  // SkImage/SkSurface references were released on the owning render thread.
  delete static_cast<D3D12SpectralState*>(owned);
}
bool initialize_slot(D3D12SpectralState& state, D3D12SpectralSlot& slot) {
  auto& device = *state.device.Get();
  if (!spectral_d3d12_ok(device.CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
          IID_PPV_ARGS(&slot.allocator)), "create frame command allocator") ||
      !spectral_d3d12_ok(device.CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, slot.allocator.Get(),
          nullptr, IID_PPV_ARGS(&slot.commands)), "create frame command list") ||
      !spectral_d3d12_ok(slot.commands->Close(), "close new command list")) return false;
  D3D12_DESCRIPTOR_HEAP_DESC heap{};
  heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
  heap.NumDescriptors = 1;
  heap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
  if (!spectral_d3d12_ok(device.CreateDescriptorHeap(&heap, IID_PPV_ARGS(&slot.texture_heap)),
          "create input-alpha descriptor heap")) return false;
  heap.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
  heap.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
  if (!spectral_d3d12_ok(device.CreateDescriptorHeap(&heap, IID_PPV_ARGS(&slot.target_heap)),
          "create radiance descriptor heap")) return false;
  slot.completed_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  return slot.completed_event || spectral_d3d12_error("could not create asynchronous frame retirement event");
}
}
D3D12SpectralBuffer::~D3D12SpectralBuffer() {
  if (mapped) resource->Unmap(0, nullptr);
}
bool D3D12SpectralBuffer::allocate(ID3D12Device& device, std::uint64_t bytes, bool host) {
  constexpr std::uint64_t maximum = 128ULL * 1024 * 1024;
  if (bytes > maximum) return spectral_d3d12_error("per-buffer 128 MiB budget exceeded");
  if (resource) return spectral_d3d12_error("cannot replace a retained optical allocation in place");
  const auto next = std::bit_ceil(std::max<std::uint64_t>(bytes, D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT));
  D3D12_HEAP_PROPERTIES heap{};
  heap.Type = host ? D3D12_HEAP_TYPE_UPLOAD : D3D12_HEAP_TYPE_DEFAULT;
  D3D12_RESOURCE_DESC info{};
  info.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
  info.Width = next;
  info.Height = 1;
  info.DepthOrArraySize = 1;
  info.MipLevels = 1;
  info.SampleDesc.Count = 1;
  info.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
  info.Flags = host ? D3D12_RESOURCE_FLAG_NONE : D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
  const auto initial = host ? D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_COMMON;
  Microsoft::WRL::ComPtr<ID3D12Resource> allocation;
  if (!spectral_d3d12_ok(device.CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &info, initial,
          nullptr, IID_PPV_ARGS(&allocation)), "allocate bounded optical buffer")) return false;
  void* address{};
  const D3D12_RANGE no_reads{0, 0};
  if (host && !spectral_d3d12_ok(allocation->Map(0, &no_reads, &address), "map optical intent upload")) return false;
  resource = std::move(allocation);
  capacity = next;
  mapped = static_cast<std::byte*>(address);
  state = initial;
  return true;
}
D3D12SpectralSlot::~D3D12SpectralSlot() {
  if (completed_event) CloseHandle(completed_event);
}
D3D12SpectralState::~D3D12SpectralState() {
  if (retirement) CloseThreadpoolWait(retirement);
}
D3D12SpectralCache::D3D12SpectralCache() = default;
D3D12SpectralCache::~D3D12SpectralCache() {
  // The public Skia wrappers stay render-thread-owned. Native resources and
  // allocation tokens outlive them if shutdown overlaps queued GPU work.
  for (auto& image : images_) { image.input.reset(); image.output.reset(); }
  if (!state_ || !state_->finished) return;
  D3D12SpectralSlot* last{};
  for (const auto& slot : state_->slots)
    if (slot && (!last || slot->completion > last->completion)) last = slot.get();
  if (!last || last->completion <= state_->finished->GetCompletedValue()) return;
  // Events were registered before submission, and the wait was allocated at
  // initialization: teardown cannot fail to allocate a retirement callback.
  auto* owned = state_.release();
  SetThreadpoolWait(owned->retirement, last->completed_event, nullptr);
}
bool D3D12SpectralCache::initialize(ID3D12Resource& resource) {
  if (failed_) return false;
  Microsoft::WRL::ComPtr<ID3D12Device> device;
  if (!spectral_d3d12_ok(resource.GetDevice(IID_PPV_ARGS(&device)), "get Skia D3D12 device")) return false;
  if (attempted_) return state_ && state_->pipelines.beam && state_->device.Get() == device.Get();
  attempted_ = true;
  auto state = std::make_unique<D3D12SpectralState>();
  state->device = std::move(device);
  if (!state->pipelines.initialize(*state->device.Get())) return false;
  D3D12_COMMAND_QUEUE_DESC queue{};
  queue.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
  if (!spectral_d3d12_ok(state->device->CreateCommandQueue(&queue, IID_PPV_ARGS(&state->queue)), "create optical queue") ||
      !spectral_d3d12_ok(state->device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state->input_ready)), "create input fence") ||
      !spectral_d3d12_ok(state->device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&state->finished)), "create radiance fence")) return false;
  state->retirement = CreateThreadpoolWait(retire, state.get(), nullptr);
  if (!state->retirement) return spectral_d3d12_error("could not create asynchronous native resource retirement");
  state_ = std::move(state);
  return true;
}
D3D12SpectralSlot* D3D12SpectralCache::acquire() {
  if (failed_) return nullptr;
  const auto completed = state_->finished->GetCompletedValue();
  if (completed == std::numeric_limits<std::uint64_t>::max()) {
    failed_ = true;
    (void)spectral_d3d12_error("GPU device removed");
    return nullptr;
  }
  D3D12SpectralSlot* available{};
  auto unused = state_->slots.size();
  // Reap every completed draw, even when an earlier command slot is reusable:
  // otherwise old images, uploads and grown scratch generations stay retained.
  for (std::size_t i = 0; i < state_->slots.size(); ++i) {
    auto& slot = state_->slots[i];
    if (!slot) {
      if (unused == state_->slots.size()) unused = i;
      continue;
    }
    if (slot->completion > completed) continue;
    images_[i].input.reset(); images_[i].output.reset();
    slot->input = {}; slot->output = {};
    slot->scratch = {}; slot->upload.reset(); slot->completion = 0;
    if (!available) available = slot.get();
  }
  if (!available) {
    if (unused == state_->slots.size()) {
      (void)spectral_d3d12_error("64 optical draws are still in flight; refusing additional work without a CPU wait");
      return nullptr;
    }
    auto created = std::make_unique<D3D12SpectralSlot>();
    created->index = unused;
    if (!initialize_slot(*state_, *created)) { failed_ = true; return nullptr; }
    available = created.get();
    state_->slots[unused] = std::move(created);
  }
  if (!spectral_d3d12_ok(available->allocator->Reset(), "reset retired frame allocator") ||
      !spectral_d3d12_ok(available->commands->Reset(available->allocator.Get(), nullptr), "reset retired frame commands")) {
    failed_ = true;
    return nullptr;
  }
  return available;
}
void D3D12SpectralCache::retain(D3D12SpectralSlot& slot, const sk_sp<SkImage>& input, SkSurface& output) {
  images_[slot.index] = {input, sk_ref_sp(&output)};
}
}
