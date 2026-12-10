#include "flood_fill_compute.hpp"
#include "buffer_compute.hpp"
#include "flood_fill_shader_data.hpp"
#include <cstddef>
#include <cstring>
#include <limits>

namespace vecto::renderer::detail {
FloodFillDispatch flood_fill_dispatch(const FloodFillLayout& layout) {
  if (layout.width <= 0 || layout.height <= 0) return {};
  constexpr auto limit = std::uint64_t{std::numeric_limits<std::uint32_t>::max()};
  const auto wide_width = static_cast<std::uint64_t>(layout.width);
  const auto wide_height = static_cast<std::uint64_t>(layout.height);
  const auto pitch = (wide_width * 8 + 255) & ~std::uint64_t{255};
  const auto image = pitch * wide_height;
  const auto count = wide_width * wide_height;
  const bool wraps = layout.wrap_x || layout.wrap_y;
  const auto params = image;
  const auto labels = params + (layout.params ? image : 0);
  const auto pieces = labels + 4 * count;
  const auto records = (pieces + (wraps ? 4 * count : 0) + 7) & ~std::uint64_t{7};
  const auto extents = records + 24 * count;
  const auto offsets = extents + (layout.gradient ? 8 * count : 0);
  const auto global = offsets + (wraps ? 8 * count : 0);
  const auto output = (global + 16 + 511) & ~std::uint64_t{511};
  if (pitch > limit || output + image > limit) return {};

  FloodFillDispatch p;
  p.width = static_cast<std::uint32_t>(wide_width);
  p.height = static_cast<std::uint32_t>(wide_height);
  p.pitch = static_cast<std::uint32_t>(pitch);
  p.labels = static_cast<std::uint32_t>(labels);
  p.pieces = static_cast<std::uint32_t>(pieces);
  p.records = static_cast<std::uint32_t>(records);
  p.extents = static_cast<std::uint32_t>(extents);
  p.offsets = static_cast<std::uint32_t>(offsets);
  p.params = static_cast<std::uint32_t>(params);
  p.global = static_cast<std::uint32_t>(global);
  p.output = static_cast<std::uint32_t>(output);
  p.flags = (layout.wrap_x ? kFloodFillWrapX : 0) | (layout.wrap_y ? kFloodFillWrapY : 0) |
            (layout.params ? kFloodFillParams : 0);
  p.output_kind = layout.gradient ? 2 : 0;
  return p;
}

std::vector<std::uint32_t> flood_fill_phases(const FloodFillDispatch& p) {
  // Clear, label per tile, join tile borders, flatten; then the torus joins and the
  // piece moves when the cell wraps; area and centroid sums, island values, the
  // Gradient extents and the output.
  const bool wraps = (p.flags & (kFloodFillWrapX | kFloodFillWrapY)) != 0;
  std::vector<std::uint32_t> phases;
  phases.reserve(12);
  for (const std::uint32_t phase : {0U, 1U, 2U, 3U}) phases.push_back(phase);
  if (wraps) {
    phases.push_back(10);
    phases.push_back(11);
  }
  phases.push_back(4);
  if (wraps) {
    phases.push_back(12);
    phases.push_back(13);
  }
  phases.push_back(5);
  if (p.output_kind == 2) phases.push_back(6);
  phases.push_back(7);
  return phases;
}

bool flood_fill_compute(SkSurface& output, const sk_sp<SkImage>& input, const sk_sp<SkImage>& params,
                        const FloodFillDispatch& dispatch) {
  if (dispatch.width == 0 || dispatch.height == 0) return false;
  if (((dispatch.flags & kFloodFillParams) != 0) != bool(params)) return false;
  static const BufferComputeProgram program{"Flood Fill", kFloodFillSpirv, sizeof(kFloodFillSpirv),
                                            sizeof(FloodFillDispatch) / 4};
  BufferComputeJob job;
  job.program = &program;
  job.constants.resize(sizeof(dispatch) / 4);
  std::memcpy(job.constants.data(), &dispatch, sizeof(dispatch));
  job.phase_word = offsetof(FloodFillDispatch, phase) / 4;
  job.input_bottom_up_word = offsetof(FloodFillDispatch, input_bottom_up) / 4;
  job.width = dispatch.width;
  job.height = dispatch.height;
  job.pitch = dispatch.pitch;
  job.output = dispatch.output;
  job.bytes = dispatch.bytes();
  if (params)
    job.inputs.push_back({params, dispatch.params, dispatch.pitch, offsetof(FloodFillDispatch, params_bottom_up) / 4});
  // One group per 16x16 tile; every pass covers the whole cell.
  const auto tiles_x = (dispatch.width + 15) / 16, tiles_y = (dispatch.height + 15) / 16;
  for (const auto phase : flood_fill_phases(dispatch)) job.passes.push_back({phase, tiles_x, tiles_y});
  return run_buffer_compute(output, input, std::move(job));
}
} // namespace vecto::renderer::detail
