#include "windows_output_allocator.hpp"
#include "vecto/core/resource_budget.hpp"
// Already pinned/built as part of Skia; do not introduce a second allocator binary.
#include "third_party/externals/d3d12allocator/src/D3D12MemAlloc.h"
#include <memory>
#include <optional>
#include <wrl/client.h>
#include <utility>

namespace vecto::renderer {
namespace {
// The pinned D3D12MA API has Release(), not COM AddRef()/Release() semantics.
struct Release { template<class T> void operator()(T* value) const noexcept { if (value) value->Release(); } };
using Owner = std::shared_ptr<D3D12MA::Allocator>;
using Allocation = std::unique_ptr<D3D12MA::Allocation,Release>;
class OutputAllocation final : public GrD3DAlloc {
 public:
  OutputAllocation(Owner owner, Allocation allocation, core::ResourceBudget::Lease charge = {})
      : owner_(std::move(owner)), charge_(std::move(charge)), allocation_(std::move(allocation)) {}
  D3D12MA::Allocation* native() const { return allocation_.get(); }
  D3D12MA::Allocator* allocator() const { return owner_.get(); }
 private:
  // A Skia alias can outlive the allocator adapter. Release allocation first.
  Owner owner_;
  core::ResourceBudget::Lease charge_;
  Allocation allocation_;
};
class OutputAllocator final : public GrD3DMemoryAllocator {
 public:
  OutputAllocator(Owner original, Owner compact, ID3D12Device* device, std::size_t preference,
                  const core::ResourceBudget* budget)
      : original_(std::move(original)), small_(std::move(compact)), device_(device), preference_(preference),
        budget_(budget ? std::optional(*budget) : std::nullopt) {}
  gr_cp<ID3D12Resource> createResource(D3D12_HEAP_TYPE heap_type,
      const D3D12_RESOURCE_DESC* description, D3D12_RESOURCE_STATES state,
      sk_sp<GrD3DAlloc>* allocation, const D3D12_CLEAR_VALUE* clear) override {
    D3D12MA::ALLOCATION_DESC request{}; request.HeapType=heap_type;
    core::ResourceBudget::Lease charge;
    if (budget_) {
      // No uncharged pool block. Aliasing that needs a pooled heap fails through
      // the renderer's existing explicit no-fallback path for bounded output.
      request.Flags = D3D12MA::ALLOCATION_FLAG_COMMITTED;
      try { charge = budget_->reserve(device_->GetResourceAllocationInfo(0,1,description).SizeInBytes,
                                      "GPU output allocation"); }
      catch (const core::ResourceLimit&) { return {}; }
    }
    // D3D12MA switches to committed (non-aliasable) resources above half its
    // preferred block size. Keep original pooling for larger device-local
    // resources, including Ganesh's BGRA mip-generation aliases. Tiny textures
    // and host-visible pools need not reserve the default 32 MiB minimum block.
    const bool original_policy=heap_type==D3D12_HEAP_TYPE_DEFAULT && preference_ &&
        device_->GetResourceAllocationInfo(0,1,description).SizeInBytes>preference_/2;
    const auto& owner=original_policy ? original_ : small_;
    D3D12MA::Allocation* native{};
    gr_cp<ID3D12Resource> resource;
    const auto result=owner->CreateResource(&request,description,state,clear,&native,IID_PPV_ARGS(&resource));
    Allocation owned(native);
    if (FAILED(result)) return {};
    // Allocation tokens remember their originating pool, including for aliases.
    // Large host-visible buffers still allocate above the pool preference.
    *allocation=sk_make_sp<OutputAllocation>(owner,std::move(owned),std::move(charge));
    return resource;
  }
  gr_cp<ID3D12Resource> createAliasingResource(sk_sp<GrD3DAlloc>& allocation,
      std::uint64_t offset, const D3D12_RESOURCE_DESC* description,
      D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE* clear) override {
    if (!allocation) return {};
    const auto* owned=static_cast<const OutputAllocation*>(allocation.get());
    gr_cp<ID3D12Resource> resource;
    if (FAILED(owned->allocator()->CreateAliasingResource(owned->native(),offset,description,state,clear,
        IID_PPV_ARGS(&resource)))) return {};
    return resource;
  }
 private:
  Owner original_, small_;
  Microsoft::WRL::ComPtr<ID3D12Device> device_;
  std::size_t preference_{};
  std::optional<core::ResourceBudget> budget_;
};
}
sk_sp<GrD3DMemoryAllocator> make_output_allocator(
    IDXGIAdapter* adapter, ID3D12Device* device, std::size_t preferred_small_heap_bytes,
    const core::ResourceBudget* budget) {
  const auto make=[&](std::size_t bytes) -> Owner {
    D3D12MA::ALLOCATOR_DESC description{};
    description.pAdapter=adapter; description.pDevice=device;
    description.Flags=D3D12MA::ALLOCATOR_FLAG_SINGLETHREADED;
    description.PreferredBlockSize=bytes;
    D3D12MA::Allocator* native{};
    const auto result=D3D12MA::CreateAllocator(&description,&native);
    Owner owner(native,Release{});
    return FAILED(result) ? Owner{} : owner;
  };
  auto local=make(0);
  auto compact=preferred_small_heap_bytes ? make(preferred_small_heap_bytes) : local;
  if (!local || !compact) return {};
  return sk_make_sp<OutputAllocator>(std::move(local),std::move(compact),device,preferred_small_heap_bytes,budget);
}
}
