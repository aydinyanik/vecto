#include "spectral_d3d12_dispatch.hpp"
#include "../spectral_refraction_compute.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <limits>
#include <utility>

namespace vecto::renderer::spectral {
namespace {
static_assert(offsetof(Curve, p0) == 0 && offsetof(Curve, p1) == 8 && offsetof(Curve, p2) == 16 &&
    offsetof(Curve, p3) == 24 && offsetof(Curve, topology) == 32);
static_assert(offsetof(Node, lo) == 0 && offsetof(Node, hi) == 8 && offsetof(Node, curve) == 16);
static_assert(offsetof(Light, origin) == 0 && offsetof(Light, direction) == 16 && offsetof(Light, color) == 32);
static_assert(offsetof(Segment, a) == 0 && offsetof(Segment, b) == 8 && offsetof(Segment, color) == 16 && offsetof(Segment, route) == 32);
static_assert(offsetof(Parameters, extent) == 0 && offsetof(Parameters, samples) == 16 &&
    offsetof(Parameters, optics) == 32 && offsetof(Parameters, coverage) == 48 && offsetof(Parameters, to_pixel_x) == 64 &&
    offsetof(Parameters, to_pixel_y) == 80 && offsetof(Parameters, tiles) == 96);
constexpr auto readable = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
constexpr std::uint64_t maximum_work = 65535ULL * 64;
constexpr std::uint64_t aligned(std::uint64_t bytes) noexcept { return (bytes + 255) & ~255ULL; }

bool valid_frame(const Frame& frame, const D3D12SpectralSlot& slot) {
  const auto& p = frame.parameters;
  if (!p.extent[0] || !p.extent[1] || p.extent[0] > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION ||
      p.extent[1] > D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION || p.extent[2] != frame.curves.size() ||
      !std::has_single_bit(p.extent[3]) || p.extent[3] > maximum_work || p.extent[3] < p.extent[2] ||
      frame.nodes.size() != 2ULL * p.extent[3] || p.samples[0] != frame.lights.size() ||
      p.samples[1] < 2 || p.samples[2] < 2 || p.samples[2] != frame.wavelengths.size() ||
      p.samples[3] == 0 || p.samples[3] > 32 || p.tiles[0] != (p.extent[0] + 15) / 16 ||
      p.tiles[1] != (p.extent[1] + 15) / 16)
    return spectral_d3d12_error("invalid shared frame extents, counts or optical storage layout");
  const auto endpoints = std::uint64_t(p.samples[0]) * p.samples[1];
  if (endpoints > maximum_work / p.samples[2])
    return spectral_d3d12_error("transport dispatch exceeds the bounded one-dimensional GPU work budget");
  const auto rays = endpoints * p.samples[2];
  if (rays * p.samples[3] * 12 > std::numeric_limits<UINT>::max())
    return spectral_d3d12_error("filled beam vertex count exceeds the D3D12 draw limit");
  const auto source = slot.input.fResource->GetDesc(), target = slot.output.fResource->GetDesc();
  if (source.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || target.Dimension != source.Dimension ||
      source.Width != p.extent[0] || source.Height != p.extent[1] ||
      target.Width != p.extent[0] || target.Height != p.extent[1] ||
      source.DepthOrArraySize != 1 || target.DepthOrArraySize != 1 ||
      source.SampleDesc.Count != 1 || target.SampleDesc.Count != 1 ||
      (source.Flags & D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE) != 0 ||
      (target.Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET) == 0)
    return spectral_d3d12_error("requires exact-size, single-sample 2D input and render-target textures");
  return true;
}
void transition(ID3D12GraphicsCommandList& command, ID3D12Resource* resource,
    D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) {
  if (from == to) return;
  D3D12_RESOURCE_BARRIER barrier{};
  barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
  barrier.Transition = {resource, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, from, to};
  command.ResourceBarrier(1, &barrier);
}
void transition(ID3D12GraphicsCommandList& command, D3D12SpectralBuffer& buffer, D3D12_RESOURCE_STATES to) {
  transition(command, buffer.resource.Get(), buffer.state, to);
  buffer.state = to;
}
void uav_barrier(ID3D12GraphicsCommandList& command) {
  D3D12_RESOURCE_BARRIER barrier{};
  barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
  command.ResourceBarrier(1, &barrier); // Order all phase outputs before their consumers.
}
}

bool record_spectral_d3d12(D3D12SpectralState& state, D3D12SpectralSlot& slot, const Frame& frame, bool bottom_up) {
  if (!valid_frame(frame, slot)) return false;
  auto p = frame.parameters;
  p.tiles[2] = bottom_up ? 1U : 0U;
  const auto rays = p.samples[0] * p.samples[1] * p.samples[2];
  const std::array<std::uint64_t, 5> sizes{sizeof(p),
      std::max<std::size_t>(1, frame.curves.size()) * sizeof(Curve),
      std::max<std::size_t>(1, frame.lights.size()) * sizeof(Light),
      frame.wavelengths.size() * sizeof(Float4), frame.nodes.size() * sizeof(Node)};
  std::array<std::uint64_t, 5> offsets{};
  std::uint64_t bytes{};
  for (std::size_t i = 0; i < sizes.size(); ++i) { offsets[i] = bytes; bytes += aligned(sizes[i]); }
  // Nodes have their own UAV resource: an SRV and a writable UAV must not alias
  // the same buffer resource state. Scratch is shared across ordered draws;
  // CPU-written upload data remains private until each draw completes.
  const std::array<std::shared_ptr<D3D12SpectralBuffer>*, 5> buffers{
      &state.scratch.data, &state.scratch.nodes, &state.scratch.segments, &state.scratch.tiles, &state.scratch.connections};
  const std::array<std::uint64_t, 5> required{offsets[4], sizes[4],
      std::uint64_t(rays) * p.samples[3] * sizeof(Segment), std::uint64_t(p.tiles[0]) * p.tiles[1] * sizeof(Vec2),
      std::uint64_t(rays) * sizeof(std::uint32_t)};
  std::uint64_t retained{};
  for (std::size_t i = 0; i < buffers.size(); ++i) {
    if (required[i] > 128ULL * 1024 * 1024) return spectral_d3d12_error("optical buffer exceeds 128 MiB budget");
    const auto capacity = *buffers[i] ? (*buffers[i])->capacity : 0;
    retained += std::max(capacity, std::bit_ceil(std::max<std::uint64_t>(D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT, required[i])));
  }
  if (retained > kSpectralScratchBudget) return spectral_d3d12_error("shared optical scratch exceeds 256 MiB budget");
  if (bytes > 128ULL * 1024 * 1024) return spectral_d3d12_error("optical upload exceeds 128 MiB buffer budget");
  auto uploads = std::bit_ceil(std::max<std::uint64_t>(D3D12_DEFAULT_RESOURCE_PLACEMENT_ALIGNMENT, bytes));
  for (const auto& draw : state.slots) if (draw && draw->upload) uploads += draw->upload->capacity;
  if (uploads > kSpectralUploadBudget) return spectral_d3d12_error("in-flight optical uploads exceed 256 MiB aggregate budget");
  for (std::size_t i = 0; i < buffers.size(); ++i) {
    auto& buffer = *buffers[i];
    if (buffer && buffer->capacity >= required[i]) continue;
    auto next = std::make_shared<D3D12SpectralBuffer>();
    if (!next->allocate(*state.device.Get(), required[i], false)) return false;
    buffer = std::move(next);
  }
  // Power-of-two, growth-only generations total less than twice the latest
  // scratch capacity, even when every older generation is still in flight.
  slot.scratch = state.scratch;
  slot.upload = std::make_unique<D3D12SpectralBuffer>();
  if (!slot.upload->allocate(*state.device.Get(), bytes, true)) return false;
  auto& scratch = slot.scratch;
  auto* upload = slot.upload->mapped;
  std::memset(upload, 0, static_cast<std::size_t>(bytes));
  const auto copy = [&](std::size_t at, const void* data, std::size_t length) {
    if (length) std::memcpy(upload + offsets[at], data, length);
  };
  copy(0, &p, sizeof(p));
  copy(1, frame.curves.data(), frame.curves.size() * sizeof(Curve));
  copy(2, frame.lights.data(), frame.lights.size() * sizeof(Light));
  copy(3, frame.wavelengths.data(), frame.wavelengths.size() * sizeof(Float4));
  copy(4, frame.nodes.data(), frame.nodes.size() * sizeof(Node));

  D3D12_SHADER_RESOURCE_VIEW_DESC source{};
  source.Format = kSpectralFormat;
  source.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
  source.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
  source.Texture2D.MipLevels = 1;
  state.device->CreateShaderResourceView(slot.input.fResource.get(), &source,
      slot.texture_heap->GetCPUDescriptorHandleForHeapStart());
  D3D12_RENDER_TARGET_VIEW_DESC target{};
  target.Format = kSpectralFormat;
  target.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
  const auto rtv = slot.target_heap->GetCPUDescriptorHandleForHeapStart();
  state.device->CreateRenderTargetView(slot.output.fResource.get(), &target, rtv);

  auto& command = *slot.commands.Get();
  // The preceding job's beam vertex reads must finish before this job rewrites
  // shared UAVs. This applies across command-list submissions on this queue.
  uav_barrier(command);
  transition(command, slot.input.fResource.get(), slot.input.fResourceState, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
  transition(command, slot.output.fResource.get(), slot.output.fResourceState, D3D12_RESOURCE_STATE_RENDER_TARGET);
  transition(command, *scratch.data, D3D12_RESOURCE_STATE_COPY_DEST);
  transition(command, *scratch.nodes, D3D12_RESOURCE_STATE_COPY_DEST);
  command.CopyBufferRegion(scratch.data->resource.Get(), 0, slot.upload->resource.Get(), 0, offsets[4]);
  command.CopyBufferRegion(scratch.nodes->resource.Get(), 0, slot.upload->resource.Get(), offsets[4], sizes[4]);
  transition(command, *scratch.data, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
  for (auto* buffer : {scratch.nodes.get(), scratch.segments.get(), scratch.tiles.get(), scratch.connections.get()})
    transition(command, *buffer, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
  ID3D12DescriptorHeap* heap = slot.texture_heap.Get();
  command.SetDescriptorHeaps(1, &heap);
  const auto bind = [&](bool graphics) {
    const auto srv = [&](UINT binding, std::uint64_t address) {
      if (graphics) command.SetGraphicsRootShaderResourceView(spectral_binding_root(binding), address);
      else command.SetComputeRootShaderResourceView(spectral_binding_root(binding), address);
    };
    const auto uav = [&](UINT binding, const D3D12SpectralBuffer& buffer) {
      const auto address = buffer.resource->GetGPUVirtualAddress();
      if (graphics) command.SetGraphicsRootUnorderedAccessView(spectral_binding_root(binding), address);
      else command.SetComputeRootUnorderedAccessView(spectral_binding_root(binding), address);
    };
    const auto address = scratch.data->resource->GetGPUVirtualAddress();
    srv(0, address + offsets[0]); srv(1, address + offsets[1]);
    srv(4, address + offsets[2]); srv(5, address + offsets[3]);
    uav(2, *scratch.nodes); uav(3, *scratch.segments); uav(6, *scratch.tiles); uav(8, *scratch.connections);
    const auto texture = slot.texture_heap->GetGPUDescriptorHandleForHeapStart();
    if (graphics) command.SetGraphicsRootDescriptorTable(spectral_binding_root(7), texture);
    else command.SetComputeRootDescriptorTable(spectral_binding_root(7), texture);
  };
  command.SetComputeRootSignature(state.pipelines.root.Get());
  command.SetPipelineState(state.pipelines.trace.Get());
  bind(false);
  const auto dispatch = [&](UINT phase, UINT offset, UINT count) {
    if (!count) return;
    uav_barrier(command);
    const std::array<UINT, 4> constants{phase, offset, count, 0};
    command.SetComputeRoot32BitConstants(kSpectralDispatchRoot, 4, constants.data(), 0);
    command.Dispatch((count + 63) / 64, 1, 1);
  };
  if (p.coverage[1] > 0) dispatch(4, 0, p.tiles[0] * p.tiles[1]);
  else {
    dispatch(0, 0, p.extent[3]);
    for (auto count = p.extent[3] / 2; count; count /= 2) dispatch(1, count, count);
  }
  dispatch(2, 0, rays);
  dispatch(3, 0, rays);
  uav_barrier(command);

  constexpr float clear[4]{};
  command.ClearRenderTargetView(rtv, clear, 0, nullptr);
  command.SetGraphicsRootSignature(state.pipelines.root.Get());
  command.SetPipelineState(state.pipelines.beam.Get());
  bind(true);
  const std::array<UINT, 4> unused{};
  command.SetGraphicsRoot32BitConstants(kSpectralDispatchRoot, 4, unused.data(), 0);
  command.OMSetRenderTargets(1, &rtv, FALSE, nullptr);
  const D3D12_VIEWPORT viewport{0, 0, float(p.extent[0]), float(p.extent[1]), 0, 1};
  const D3D12_RECT scissor{0, 0, static_cast<LONG>(p.extent[0]), static_cast<LONG>(p.extent[1])};
  command.RSSetViewports(1, &viewport);
  command.RSSetScissorRects(1, &scissor);
  command.IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  command.DrawInstanced(rays * p.samples[3] * 12, 1, 0, 0);
  transition(command, slot.input.fResource.get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, readable);
  transition(command, slot.output.fResource.get(), D3D12_RESOURCE_STATE_RENDER_TARGET, readable);
  // Explicitly finish all reads/writes in COMMON so the next queued draw has a
  // known start state, including D3D12's buffer decay at submission boundaries.
  for (auto* buffer : {scratch.data.get(), scratch.nodes.get(), scratch.segments.get(), scratch.tiles.get(), scratch.connections.get()})
    transition(command, *buffer, D3D12_RESOURCE_STATE_COMMON);
  return spectral_d3d12_ok(command.Close(), "close optical compute/beam commands");
}
}
