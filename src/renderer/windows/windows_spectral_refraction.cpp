#include "../spectral_refraction_compute.hpp"
#include "../skia_render_caches.hpp"
#include "spectral_d3d12_dispatch.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/d3d/GrD3DBackendSemaphore.h"
#include "include/gpu/ganesh/d3d/GrD3DBackendSurface.h"

namespace vecto::renderer::spectral {
bool compute(SkSurface& output, const sk_sp<SkImage>& input, const Frame& frame) {
  auto* context = GrAsDirectContext(output.recordingContext());
  if (!context || !input) return false;
  GrBackendTexture source;
  GrSurfaceOrigin origin{};
  if (!SkImages::GetBackendTextureFromImage(input, &source, true, &origin)) return false;
  auto destination = SkSurfaces::GetBackendTexture(&output, SkSurfaces::BackendHandleAccess::kDiscardWrite);
  // Flush only submits; it never asks Ganesh for CPU synchronization.
  context->flushAndSubmit();
  const auto from = GrBackendTextures::GetD3DTextureResourceInfo(source);
  const auto to = GrBackendTextures::GetD3DTextureResourceInfo(destination);
  if (!from.fResource || !to.fResource || from.fResource == to.fResource ||
      from.fFormat != kSpectralFormat || to.fFormat != kSpectralFormat ||
      from.fSampleCount != 1 || to.fSampleCount != 1)
    return spectral_d3d12_error("requires distinct F16 single-sample Skia D3D12 textures");
  auto& cache = detail::render_caches().get<D3D12SpectralCache>();
  if (!cache.initialize(*from.fResource.get())) return false;
  auto& state = cache.state();
  Microsoft::WRL::ComPtr<ID3D12Device> output_device;
  if (!spectral_d3d12_ok(to.fResource->GetDevice(IID_PPV_ARGS(&output_device)), "get output device")) return false;
  if (output_device.Get() != state.device.Get()) return spectral_d3d12_error("input and output use different D3D12 devices");
  auto* slot = cache.acquire();
  if (!slot) return false;
  slot->input = from;
  slot->output = to;
  cache.retain(*slot, input, output);
  if (!record_spectral_d3d12(state, *slot, frame, origin == kBottomLeft_GrSurfaceOrigin)) {
    cache.fail(); // Recorded resource states must never be reused without submission.
    return false;
  }

  // Ganesh -> native queue: input and any preceding texture users finish first.
  GrD3DFenceInfo ready;
  ready.fFence = gr_ref_cp(state.input_ready.Get());
  ready.fValue = ++state.input_value;
  auto semaphore = GrBackendSemaphores::MakeD3D(ready);
  GrFlushInfo flush;
  flush.fNumSemaphores = 1;
  flush.fSignalSemaphores = &semaphore;
  if (context->flush(flush) != GrSemaphoresSubmitted::kYes || !context->submit()) {
    cache.fail();
    return spectral_d3d12_error("Ganesh could not signal input readiness");
  }
  if (!spectral_d3d12_ok(state.queue->Wait(state.input_ready.Get(), ready.fValue), "enqueue input fence wait")) {
    cache.fail();
    return false;
  }
  const auto value = state.finished_value + 1;
  if (!ResetEvent(slot->completed_event) ||
      !spectral_d3d12_ok(state.finished->SetEventOnCompletion(value, slot->completed_event), "arm frame retirement event")) {
    cache.fail();
    return false;
  }
  slot->completion = state.finished_value = value;
  ID3D12CommandList* commands = slot->commands.Get();
  state.queue->ExecuteCommandLists(1, &commands);
  if (!spectral_d3d12_ok(state.queue->Signal(state.finished.Get(), value), "signal optical completion")) {
    // Work may already be executing. Retain the slot and abandon Ganesh rather
    // than expose unsynchronized textures or recycle its backing allocation.
    cache.fail();
    context->abandonContext();
    return false;
  }

  // Native queue -> Ganesh: subsequent sampling/reuse waits on the GPU only.
  GrD3DFenceInfo finished;
  finished.fFence = gr_ref_cp(state.finished.Get());
  finished.fValue = value;
  semaphore = GrBackendSemaphores::MakeD3D(finished);
  if (!context->wait(1, &semaphore, false)) {
    cache.fail();
    context->abandonContext();
    return spectral_d3d12_error("Ganesh could not wait for native optical output");
  }
  constexpr auto readable = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
  GrBackendTextures::SetD3DResourceState(&source, readable);
  GrBackendTextures::SetD3DResourceState(&destination, readable);
  return true;
}
}
