#include "windows_output_context.hpp"
#include "vecto/core/resource_budget.hpp"
#include "windows_output_allocator.hpp"
#include "windows_shared_context.hpp"
#include "../gpu_shader_cache.hpp"
#include "include/gpu/ganesh/d3d/GrD3DBackendContext.h"
#include "include/gpu/ganesh/d3d/GrD3DDirectContext.h"
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

namespace vecto::renderer {
sk_sp<GrDirectContext> make_output_context(std::size_t preferred_small_heap_bytes, const core::ResourceBudget* budget) {
  using Microsoft::WRL::ComPtr;
  ComPtr<IDXGIFactory4> factory;
  if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.ReleaseAndGetAddressOf())))) return {};
  for (UINT index = 0;; ++index) {
    ComPtr<IDXGIAdapter1> adapter;
    const auto enumerated = factory->EnumAdapters1(index, adapter.ReleaseAndGetAddressOf());
    if (FAILED(enumerated)) break;
    DXGI_ADAPTER_DESC1 description{};
    if (FAILED(adapter->GetDesc1(&description)) || (description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) continue;
    ComPtr<ID3D12Device> device;
    if (FAILED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0,
        IID_PPV_ARGS(device.ReleaseAndGetAddressOf())))) continue;
    D3D12_COMMAND_QUEUE_DESC desc{};
    desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
    desc.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
    ComPtr<ID3D12CommandQueue> queue;
    if (FAILED(device->CreateCommandQueue(&desc, IID_PPV_ARGS(queue.ReleaseAndGetAddressOf())))) continue;
    GrD3DBackendContext backend;
    backend.fAdapter.retain(adapter.Get()); backend.fDevice.retain(device.Get()); backend.fQueue.retain(queue.Get());
    backend.fMemoryAllocator=make_output_allocator(adapter.Get(),device.Get(),preferred_small_heap_bytes,budget);
    if (!backend.fMemoryAllocator) continue;
    if (auto context = GrDirectContexts::MakeD3D(backend, ganesh_context_options(windows::d3d_device_tag(*adapter.Get())))) {
      context->setResourceCacheLimit(budget ? budget->usage().limit / 4 : 512ULL * 1024 * 1024);
      return context;
    }
  }
  return {};
}
} // namespace vecto::renderer
