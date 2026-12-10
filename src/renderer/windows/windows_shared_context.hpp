#pragma once

#include "../skia_render_caches.hpp"
#include "include/gpu/ganesh/GrDirectContext.h"
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <cstdio>
#include <memory>
#include <string>

namespace vecto::renderer::windows {

// The UI-thread Ganesh context shared by every native canvas window on one
// adapter (product canvas, node-graph viewer, Skottie preview). D3D12 already
// returns one device per adapter; sharing the queue and context also shares
// Ganesh's resource cache and compiled pipelines. Each window owns only its
// swap chains and fence. Output contexts keep their own queues on the device.
class SharedD3DContext final {
 public:
  SharedD3DContext() = default;
  ~SharedD3DContext();
  SharedD3DContext(const SharedD3DContext&) = delete;
  SharedD3DContext& operator=(const SharedD3DContext&) = delete;

  Microsoft::WRL::ComPtr<ID3D12Device> device;
  Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue;
  sk_sp<GrDirectContext> context;
  RenderCaches caches;  // Resources of `context`; windows bind them while drawing.
};

// Returns the live shared context for this adapter or creates it. Null, with
// an error, on failure. UI thread only.
[[nodiscard]] std::shared_ptr<SharedD3DContext> shared_canvas_context(IDXGIAdapter1& adapter,
                                                                      std::string& error);

// Device and driver identity for the persistent shader cache.
inline std::string d3d_device_tag(IDXGIAdapter1& adapter) {
  DXGI_ADAPTER_DESC1 description{};
  if (FAILED(adapter.GetDesc1(&description))) return "d3d-unknown";
  LARGE_INTEGER driver{};
  if (FAILED(adapter.CheckInterfaceSupport(__uuidof(IDXGIDevice), &driver))) driver.QuadPart = 0;
  char tag[64];
  std::snprintf(tag, sizeof(tag), "d3d-%04x-%04x-%016llx", description.VendorId, description.DeviceId,
                static_cast<unsigned long long>(driver.QuadPart));
  return tag;
}

}  // namespace vecto::renderer::windows
