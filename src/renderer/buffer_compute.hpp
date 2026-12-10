#pragma once
#include "include/core/SkImage.h"
#include "include/core/SkRefCnt.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>
class SkSurface;
namespace vecto::renderer::detail {
// A compute program over one byte-address buffer that also carries the RGBA F16
// image transfer, so no CPU pixel/label readback is needed and Skia textures need
// no storage-image usage. Code is SPIR-V on Vulkan and HLSL source (cs_5_1,
// entry "main") on Direct3D 12.
struct BufferComputeProgram {
  const char* name{};
  const void* code{};
  std::size_t code_bytes{};
  std::uint32_t constant_words{};
};
struct BufferComputePass {
  std::uint32_t phase{}, groups_x{}, groups_y{1};
  // Byte offset of a uint3 group count the program wrote into the buffer, so work
  // the GPU found unnecessary launches no groups. Negative dispatches groups_x by
  // groups_y. Backends without indirect dispatch launch the full grid; programs
  // must then make the pass a no-op themselves.
  std::int64_t indirect{-1};
  // The indirect group count lives in the persistent store instead of the job buffer.
  bool indirect_in_store{};
  // Runs another program over the same buffers and constants (null: the job's
  // program). Its constant count must match the job's.
  const BufferComputeProgram* program{};
};
// A further input image copied into the job buffer before the first pass:
// RGBA F16 or RGBA F32 (Linux), rows top-down unless the runner writes 1 into
// `bottom_up_word`. Its rows start at `offset` with `pitch` bytes each.
struct BufferComputeInput {
  sk_sp<SkImage> image;
  std::uint64_t offset{};
  std::uint32_t pitch{};
  std::uint32_t bottom_up_word{};
};
// A device buffer that outlives jobs, bound beside the job buffer (binding 1 /
// register u1) so a program can keep data between frames. Jobs hold it until
// their GPU work finishes; it is released when its last owner lets go.
class BufferComputeStore {
 public:
  virtual ~BufferComputeStore() = default;
  [[nodiscard]] virtual std::uint64_t bytes() const noexcept = 0;
};
// Allocates a store on the GPU context `surface` draws to; null on failure or on
// backends without stores.
[[nodiscard]] std::shared_ptr<BufferComputeStore> make_buffer_compute_store(SkSurface& surface, std::uint64_t bytes);
struct BufferComputeJob {
  const BufferComputeProgram* program{};
  // Push/root constants; the runner writes the phase and input orientation words.
  std::vector<std::uint32_t> constants;
  std::uint32_t phase_word{}, input_bottom_up_word{};
  // The input is copied to offset 0 with this row pitch (bytes); the region at
  // `output` (same pitch) is copied back. Output rows are always top-down.
  std::uint32_t width{}, height{}, pitch{};
  std::uint64_t output{}, bytes{};
  std::vector<BufferComputePass> passes;
  // Optional: further inputs (same width and height as the main input) and a store.
  // Backends that cannot honour them fail the job.
  std::vector<BufferComputeInput> inputs;
  std::shared_ptr<BufferComputeStore> store;
};
// Output must be allocated with kTopLeft_GrSurfaceOrigin. Passes run in order with a
// full buffer barrier between them. Returns false on allocation/device failure;
// callers report an effect failure, never a CPU substitute.
[[nodiscard]] bool run_buffer_compute(SkSurface& output, const sk_sp<SkImage>& input, BufferComputeJob job);
}
