#include "../buffer_compute.hpp"
#include "../skia_render_caches.hpp"
#include "include/core/SkImage.h"
#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/d3d/GrD3DBackendSemaphore.h"
#include "include/gpu/ganesh/d3d/GrD3DBackendSurface.h"
#include "include/gpu/ganesh/d3d/GrD3DTypes.h"
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <bit>
#include <cstdio>
#include <memory>
#include <vector>

namespace vecto::renderer::detail {
namespace {
using Microsoft::WRL::ComPtr;
struct Job {
  std::uint64_t value{};
  ComPtr<ID3D12CommandAllocator> allocator;
  ComPtr<ID3D12GraphicsCommandList> commands;
  ComPtr<ID3D12Resource> buffer;
  GrD3DTextureResourceInfo input_resource, output_resource;
  sk_sp<SkImage> input;
  sk_sp<SkSurface> output;
};
struct Pipeline {
  const BufferComputeProgram* program{};
  ComPtr<ID3D12RootSignature> root;
  ComPtr<ID3D12PipelineState> pipeline;
};
struct ComputeState {
  ComPtr<ID3D12Device> device;
  ComPtr<ID3D12CommandQueue> queue;
  ComPtr<ID3D12Fence> fence;
  ComPtr<ID3D12Resource> buffer;
  std::vector<Pipeline> pipelines;
  std::uint64_t capacity{}, value{};
  std::vector<Job> jobs;
  bool failed{};
  bool retire() noexcept {
    if (failed) return false;
    if (!fence || jobs.empty() || fence->GetCompletedValue() >= jobs.back().value) return true;
    const auto event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!event) return false;
    const auto armed = fence->SetEventOnCompletion(jobs.back().value, event);
    const auto completed = SUCCEEDED(armed) ? WaitForSingleObject(event, INFINITE) : WAIT_FAILED;
    CloseHandle(event);
    return completed == WAIT_OBJECT_0;
  }
  bool initialize(ID3D12Resource& resource) {
    if (failed) return false;
    if (queue) return true;
    if (device) return false;
    if (FAILED(resource.GetDevice(IID_PPV_ARGS(&device)))) return false;
    D3D12_COMMAND_QUEUE_DESC queue_info{}; queue_info.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
    if (FAILED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)))) return false;
    return SUCCEEDED(device->CreateCommandQueue(&queue_info,IID_PPV_ARGS(&queue)));
  }
  const Pipeline* pipeline(const BufferComputeProgram& program) {
    for (const auto& entry:pipelines) if (entry.program==&program) return entry.pipeline ? &entry : nullptr;
    auto& entry=pipelines.emplace_back(Pipeline{&program});
    D3D12_ROOT_PARAMETER parameters[2]{};
    parameters[0].ParameterType=D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[0].Constants.Num32BitValues=program.constant_words;
    parameters[1].ParameterType=D3D12_ROOT_PARAMETER_TYPE_UAV;
    D3D12_ROOT_SIGNATURE_DESC signature{}; signature.NumParameters=2; signature.pParameters=parameters;
    ComPtr<ID3DBlob> bytes,errors,shader;
    if (FAILED(D3D12SerializeRootSignature(&signature,D3D_ROOT_SIGNATURE_VERSION_1,&bytes,&errors)) ||
        FAILED(device->CreateRootSignature(0,bytes->GetBufferPointer(),bytes->GetBufferSize(),IID_PPV_ARGS(&entry.root)))) return nullptr;
    const auto status=D3DCompile(program.code,program.code_bytes,program.name,nullptr,nullptr,"main","cs_5_1",
        D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_WARNINGS_ARE_ERRORS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&shader,&errors);
    if (FAILED(status)) {
      if (errors) std::fprintf(stderr,"%s: %.*s\n",program.name,static_cast<int>(errors->GetBufferSize()),static_cast<const char*>(errors->GetBufferPointer()));
      return nullptr;
    }
    D3D12_COMPUTE_PIPELINE_STATE_DESC info{}; info.pRootSignature=entry.root.Get();
    info.CS={shader->GetBufferPointer(),shader->GetBufferSize()};
    if (FAILED(device->CreateComputePipelineState(&info,IID_PPV_ARGS(&entry.pipeline)))) { entry.pipeline.Reset(); return nullptr; }
    return &entry;
  }
  bool reserve(std::uint64_t bytes) {
    std::erase_if(jobs,[&](const auto& job) { return job.value<=fence->GetCompletedValue(); });
    if (jobs.size()>=256) return false;
    if (capacity>=bytes) return true;
    const auto next=std::bit_ceil(bytes);
    if (next>512ULL*1024*1024) return false;
    D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC info{}; info.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; info.Width=next;
    info.Height=1; info.DepthOrArraySize=1; info.MipLevels=1; info.SampleDesc.Count=1;
    info.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR; info.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    ComPtr<ID3D12Resource> allocation;
    if (FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&info,D3D12_RESOURCE_STATE_COPY_SOURCE,
        nullptr,IID_PPV_ARGS(&allocation)))) return false;
    buffer=std::move(allocation); capacity=next; return true;
  }
};
struct ComputeCache {
  std::unique_ptr<ComputeState> state = std::make_unique<ComputeState>();
  ~ComputeCache() {
    // A failed completion signal/wait provides no safe resource retirement point.
    // Keep native resources and texture allocation tokens alive until process exit.
    if (state && !state->retire()) (void)state.release();
  }
};
void transition(ID3D12GraphicsCommandList& commands, ID3D12Resource* resource,
    D3D12_RESOURCE_STATES from,D3D12_RESOURCE_STATES to) {
  if (from==to) return;
  D3D12_RESOURCE_BARRIER barrier{}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  barrier.Transition={resource,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,from,to};
  commands.ResourceBarrier(1,&barrier);
}
}
bool run_buffer_compute(SkSurface& output,const sk_sp<SkImage>& input,BufferComputeJob params) {
  auto* context=GrAsDirectContext(output.recordingContext());
  if (!context || !input || !params.program) return false;
  // Extra inputs and persistent stores are Vulkan-only so far (TODO_WINDOWS.md).
  if (!params.inputs.empty() || params.store) return false;
  for (const auto& pass:params.passes) {
    if (pass.program && pass.program!=params.program) return false;
  }
  GrBackendTexture source; GrSurfaceOrigin origin{};
  if (!SkImages::GetBackendTextureFromImage(input,&source,true,&origin)) return false;
  auto destination=SkSurfaces::GetBackendTexture(&output,SkSurfaces::BackendHandleAccess::kDiscardWrite);
  context->flushAndSubmit();
  const auto from=GrBackendTextures::GetD3DTextureResourceInfo(source);
  const auto to=GrBackendTextures::GetD3DTextureResourceInfo(destination);
  if (!from.fResource || !to.fResource || from.fFormat!=DXGI_FORMAT_R16G16B16A16_FLOAT || to.fFormat!=from.fFormat) return false;
  auto& cache=*render_caches().get<ComputeCache>().state;
  if (!cache.initialize(*from.fResource.get()) || !cache.reserve(params.bytes)) return false;
  const auto* program=cache.pipeline(*params.program);
  if (!program) return false;
  params.constants.at(params.input_bottom_up_word)=origin==kBottomLeft_GrSurfaceOrigin;
  cache.jobs.reserve(cache.jobs.size() + 1);
  Job job; job.input=input; job.output=sk_ref_sp(&output); job.buffer=cache.buffer;
  job.input_resource = from;
  job.output_resource = to;
  if (FAILED(cache.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&job.allocator))) ||
      FAILED(cache.device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,job.allocator.Get(),program->pipeline.Get(),IID_PPV_ARGS(&job.commands)))) return false;
  auto& commands=*job.commands.Get();
  transition(commands,from.fResource.get(),from.fResourceState,D3D12_RESOURCE_STATE_COPY_SOURCE);
  transition(commands,to.fResource.get(),to.fResourceState,D3D12_RESOURCE_STATE_COPY_DEST);
  transition(commands,job.buffer.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COPY_DEST);
  D3D12_TEXTURE_COPY_LOCATION source_location{}; source_location.pResource=from.fResource.get();
  source_location.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
  D3D12_TEXTURE_COPY_LOCATION buffer_location{}; buffer_location.pResource=job.buffer.Get();
  buffer_location.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
  buffer_location.PlacedFootprint.Footprint={from.fFormat,params.width,params.height,1,params.pitch};
  const D3D12_BOX region{0,0,0,params.width,params.height,1};
  commands.CopyTextureRegion(&buffer_location,0,0,0,&source_location,&region);
  transition(commands,job.buffer.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
  commands.SetComputeRootSignature(program->root.Get());
  commands.SetComputeRootUnorderedAccessView(1,job.buffer->GetGPUVirtualAddress());
  for (const auto& pass:params.passes) {
    D3D12_RESOURCE_BARRIER barrier{}; barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV; barrier.UAV.pResource=job.buffer.Get();
    commands.ResourceBarrier(1,&barrier); params.constants.at(params.phase_word)=pass.phase;
    commands.SetComputeRoot32BitConstants(0,static_cast<UINT>(params.constants.size()),params.constants.data(),0);
    // Indirect passes run the full grid here; the program skips unnecessary work.
    commands.Dispatch(pass.groups_x,pass.groups_y,1);
  }
  transition(commands,job.buffer.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE);
  buffer_location.PlacedFootprint.Offset=params.output;
  source_location.pResource=to.fResource.get();
  commands.CopyTextureRegion(&source_location,0,0,0,&buffer_location,&region);
  constexpr auto readable=D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE|D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
  transition(commands,from.fResource.get(),D3D12_RESOURCE_STATE_COPY_SOURCE,readable);
  transition(commands,to.fResource.get(),D3D12_RESOURCE_STATE_COPY_DEST,readable);
  if (FAILED(commands.Close())) return false;
  GrD3DFenceInfo signal; signal.fFence=gr_ref_cp(cache.fence.Get()); signal.fValue=++cache.value;
  auto semaphore=GrBackendSemaphores::MakeD3D(signal);
  GrFlushInfo flush; flush.fNumSemaphores=1; flush.fSignalSemaphores=&semaphore;
  if (context->flush(flush)!=GrSemaphoresSubmitted::kYes || !context->submit() || FAILED(cache.queue->Wait(cache.fence.Get(),signal.fValue))) return false;
  const auto ready_value = signal.fValue;
  const auto stop_after_submission = [&] {
    cache.failed = true;
    // The successful Ganesh signal precedes all native work. Finish that primary
    // queue work before abandonment releases its other buffers and allocations.
    // Device removal reports UINT64_MAX and also ends this terminal-path wait.
    while (cache.fence->GetCompletedValue() < ready_value) Sleep(1);
    context->abandonContext();
    return false;
  };
  signal.fValue=++cache.value; job.value=signal.fValue;
  cache.jobs.push_back(std::move(job));
  ID3D12CommandList* list = cache.jobs.back().commands.Get();
  cache.queue->ExecuteCommandLists(1, &list);
  if (FAILED(cache.queue->Signal(cache.fence.Get(), signal.fValue))) {
    return stop_after_submission();
  }
  semaphore=GrBackendSemaphores::MakeD3D(signal);
  if (!context->wait(1, &semaphore, false)) {
    return stop_after_submission();
  }
  GrBackendTextures::SetD3DResourceState(&source,readable);
  GrBackendTextures::SetD3DResourceState(&destination,readable);
  return true;
}
std::shared_ptr<BufferComputeStore> make_buffer_compute_store(SkSurface&, std::uint64_t) {
  return nullptr;
}
}
