#include "windows_shared_context.hpp"
#include "../gpu_shader_cache.hpp"
#include "include/gpu/ganesh/d3d/GrD3DBackendContext.h"
#include "include/gpu/ganesh/d3d/GrD3DDirectContext.h"
#include <cstdint>
#include <map>

namespace vecto::renderer::windows {

SharedD3DContext::~SharedD3DContext() {
  if (!context) return;
  caches.clear();
  (void)gpu_shader_cache().save();
  // Every window waited for its own fence before releasing this context.
  if (!context->abandoned()) context->abandonContext();
}

std::shared_ptr<SharedD3DContext> shared_canvas_context(IDXGIAdapter1& adapter, std::string& error) {
  DXGI_ADAPTER_DESC1 description{};
  if (FAILED(adapter.GetDesc1(&description))) {
    error = "IDXGIAdapter1::GetDesc1 failed for the shared canvas context";
    return {};
  }
  const auto key = (static_cast<std::uint64_t>(static_cast<std::uint32_t>(description.AdapterLuid.HighPart)) << 32) |
                   description.AdapterLuid.LowPart;
  static std::map<std::uint64_t, std::weak_ptr<SharedD3DContext>> contexts;
  if (auto existing = contexts[key].lock()) return existing;
  const auto hresult_error = [&](const char* operation, HRESULT result) {
    char text[96];
    std::snprintf(text, sizeof(text), "%s failed (HRESULT 0x%08lx)", operation, static_cast<unsigned long>(result));
    error = text;
  };
  auto shared = std::make_shared<SharedD3DContext>();
  HRESULT result = D3D12CreateDevice(&adapter, D3D_FEATURE_LEVEL_11_0,
                                     IID_PPV_ARGS(shared->device.ReleaseAndGetAddressOf()));
  if (FAILED(result)) { hresult_error("D3D12CreateDevice", result); return {}; }
  D3D12_COMMAND_QUEUE_DESC queue_description{};
  queue_description.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
  // The interactive canvas queue outranks output contexts on the same device.
  queue_description.Priority = D3D12_COMMAND_QUEUE_PRIORITY_HIGH;
  result = shared->device->CreateCommandQueue(&queue_description,
                                              IID_PPV_ARGS(shared->queue.ReleaseAndGetAddressOf()));
  if (FAILED(result)) { hresult_error("ID3D12Device::CreateCommandQueue", result); return {}; }
  GrD3DBackendContext backend;
  backend.fAdapter.retain(&adapter);
  backend.fDevice.retain(shared->device.Get());
  backend.fQueue.retain(shared->queue.Get());
  shared->context = GrDirectContexts::MakeD3D(backend, ganesh_context_options(d3d_device_tag(adapter)));
  if (!shared->context) {
    error = "Skia Ganesh could not create its Direct3D context";
    return {};
  }
  shared->context->setResourceCacheLimit(256U * 1024U * 1024U);
  contexts[key] = shared;
  return shared;
}

}  // namespace vecto::renderer::windows
