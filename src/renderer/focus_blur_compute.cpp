#include "focus_blur_compute.hpp"

#include "focus_blur_aperture.hpp"

#include "focus_blur_gather_shader_data.hpp"
#include "focus_blur_shader_data.hpp"

#include "include/core/SkImage.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstring>

namespace vecto::renderer::detail {
namespace {

// Steps of focus_blur_compute.hlsl.
enum Step : std::uint32_t {
  compare = 1, arm = 2, ingest = 3, rows = 4, columns = 5, stats = 6, unmix = 7, push = 8, pull = 9,
  cut_clear = 10, cut_range = 11, cut_count = 12, cut_solve = 13, assign_layers = 14,
  fill_sample = 15, layer_resolve = 16, layer_pyramid = 17, finish = 18, view = 19,
};
// Indirect slots in the store header (SLOT_* in the shader).
constexpr std::uint32_t kSlotBase = 16;
constexpr std::uint32_t kSlotTiles = 0, kSlotOne = 1, kSlotRows = 2, kSlotColumns = 3, kSlotLevel = 4;
constexpr std::uint64_t kHeaderBytes = 4096;
constexpr std::uint64_t kFragmentBytes = 24, kLayerBytes = 12, kCellBytes = 32, kMomentBytes = 56, kSampleBytes = 32;
constexpr std::uint32_t kLayers = 3;     // LAYER_COUNT in the shaders
// Scratch of the layer cuts (CUT_* in the shader): header, edge table, prefix table, the
// dynamic program's best scores and back links, and the seam length per cut position.
constexpr std::uint64_t kCutBins = 128;
constexpr std::uint64_t kCutBytes =
    64 + (kCutBins * kCutBins + (kCutBins + 1) * (kCutBins + 1) + 2 * (kLayers - 1) * kCutBins + kCutBins) * 4;

std::uint64_t align(std::uint64_t value, std::uint64_t alignment) {
  return (value + alignment - 1) / alignment * alignment;
}

std::uint32_t level_count(std::uint32_t width, std::uint32_t height) {
  const auto longest = std::max(width, height);
  return longest <= 1 ? 0U : static_cast<std::uint32_t>(std::bit_width(longest - 1));
}

std::uint64_t pyramid_cells(std::uint32_t width, std::uint32_t height, std::uint32_t levels) {
  std::uint64_t cells = 0;
  for (std::uint32_t level = 1; level <= levels; ++level) {
    const std::uint64_t w = std::max(1U, (width + (1U << level) - 1) >> level);
    const std::uint64_t h = std::max(1U, (height + (1U << level) - 1) >> level);
    cells += w * h;
  }
  return cells;
}

BufferComputePass direct_pass(std::uint32_t phase, std::uint32_t groups_x, std::uint32_t groups_y) {
  BufferComputePass pass;
  pass.phase = phase;
  pass.groups_x = groups_x;
  pass.groups_y = groups_y;
  return pass;
}

BufferComputePass slot_pass(std::uint32_t phase, std::uint32_t slot) {
  BufferComputePass pass;
  pass.phase = phase;
  pass.indirect = kSlotBase + 16 * slot;
  pass.indirect_in_store = true;
  return pass;
}

std::uint32_t with_layer(Step step, std::uint32_t layer) { return step | (layer << 16); }

void add_push_pull(std::vector<BufferComputePass>& passes, std::uint32_t levels, std::uint32_t layer) {
  for (std::uint32_t level = 1; level <= levels; ++level) {
    passes.push_back(slot_pass(with_layer(push, layer) | (level << 8), kSlotLevel + level - 1));
  }
  for (std::uint32_t level = levels; level-- > 1;) {
    passes.push_back(slot_pass(with_layer(pull, layer) | (level << 8), kSlotLevel + level - 1));
  }
}

}  // namespace

FocusBlurLayout focus_blur_layout(std::uint32_t width, std::uint32_t height, bool scene, bool lens_maps, bool iris_map,
                                   bool aperture) {
  FocusBlurLayout layout;
  auto& d = layout.dispatch;
  d.width = width;
  d.height = height;
  d.pitch = static_cast<std::uint32_t>(align(std::uint64_t{width} * 8, 256));
  // lensRowBytes and lensMapBytes in the shaders derive the lens map placement.
  layout.lens_pitch = static_cast<std::uint32_t>(align(std::uint64_t{width} * 16, 256));
  d.levels = level_count(width, height);
  d.lens_maps = (lens_maps ? kFocusBlurLensMaps : 0U) | (iris_map ? kFocusBlurIrisMap : 0U) |
                 (aperture ? kFocusBlurApertureMap : 0U);
  const std::uint64_t pixels = std::uint64_t{width} * height;
  const std::uint64_t image = std::uint64_t{d.pitch} * height;
  const std::uint64_t lens_image = lens_maps ? std::uint64_t{layout.lens_pitch} * height : 0;
  const std::uint64_t iris_image = iris_map ? std::uint64_t{layout.lens_pitch} * height : 0;
  const std::uint64_t cells = pyramid_cells(width, height, d.levels);
  // Job buffer: beauty at 0, depth, lens maps, output, then the scene scratch.
  std::uint64_t cursor = align(image, 512);
  d.depth_offset = static_cast<std::uint32_t>(cursor);
  cursor = align(cursor + image, 512);
  d.lens_offset = static_cast<std::uint32_t>(cursor);
  cursor = align(cursor + lens_image, 512);
  layout.lens_b_offset = static_cast<std::uint32_t>(cursor);
  cursor = align(cursor + lens_image, 512);
  layout.iris_offset = static_cast<std::uint32_t>(cursor);
  cursor = align(cursor + iris_image, 512);
  layout.aperture_offset = static_cast<std::uint32_t>(cursor);
  cursor = align(cursor + (aperture ? std::uint64_t{kFocusBlurApertureRowBytes} * kFocusBlurApertureEdge : 0), 512);
  d.output_offset = static_cast<std::uint32_t>(cursor);
  cursor = align(cursor + image, 512);
  d.moment_offset = static_cast<std::uint32_t>(cursor);
  cursor = align(cursor + (scene ? cells * kMomentBytes : 0), 512);
  d.cut_offset = static_cast<std::uint32_t>(cursor);
  cursor = align(cursor + (scene ? kCutBytes : 0), 512);
  d.sample_offset = static_cast<std::uint32_t>(cursor);
  cursor = align(cursor + (scene ? pixels * kSampleBytes : 0), 512);
  layout.job_bytes = cursor;
  if (!scene) {
    return layout;
  }
  // Store: header, previous inputs, fragments, filled layers, layer pyramids.
  std::uint64_t at = kHeaderBytes;
  at = align(at + pixels * 12, 512);  // Previous inputs: prevOffset in the shader.
  d.frag_offset = static_cast<std::uint32_t>(at);
  at = align(at + pixels * kFragmentBytes, 512);
  d.layer_offset = static_cast<std::uint32_t>(at);
  at = align(at + kLayers * pixels * kLayerBytes, 512);
  d.layer_pyramid_offset = static_cast<std::uint32_t>(at);
  at = align(at + kLayers * cells * kCellBytes, 512);
  layout.store_bytes = at;
  return layout;
}

std::vector<BufferComputePass> focus_blur_passes(const FocusBlurDispatch& d, bool scene) {
  const std::uint32_t tiles_x = (d.width + 15) / 16, tiles_y = (d.height + 15) / 16;
  std::vector<BufferComputePass> passes;
  passes.reserve(scene ? 12 + (kLayers * 3 + 2) * std::size_t{d.levels} + kLayers * 2 : 1);
  if (scene) {
    passes.push_back(direct_pass(compare, tiles_x, tiles_y));
    passes.push_back(direct_pass(arm, 1, 1));
    passes.push_back(slot_pass(ingest, kSlotTiles));
    passes.push_back(slot_pass(rows, kSlotRows));
    passes.push_back(slot_pass(columns, kSlotColumns));
    passes.push_back(slot_pass(stats, kSlotOne));
    passes.push_back(slot_pass(unmix, kSlotTiles));
    // The depth cuts between layers, then each fragment's layer.
    passes.push_back(slot_pass(cut_clear, kSlotOne));
    passes.push_back(slot_pass(cut_range, kSlotTiles));
    passes.push_back(slot_pass(cut_count, kSlotTiles));
    passes.push_back(slot_pass(cut_solve, kSlotOne));
    passes.push_back(slot_pass(assign_layers, kSlotTiles));
    // From the top layer down: a hidden fill is kept behind the layers above it.
    for (std::uint32_t layer = kLayers; layer-- > 0;) {
      passes.push_back(slot_pass(with_layer(fill_sample, layer), kSlotTiles));
      add_push_pull(passes, d.levels, layer);
      passes.push_back(slot_pass(with_layer(layer_resolve, layer), kSlotTiles));
      for (std::uint32_t level = 1; level <= d.levels; ++level) {
        passes.push_back(slot_pass(with_layer(layer_pyramid, layer) | (level << 8), kSlotLevel + level - 1));
      }
    }
    passes.push_back(slot_pass(finish, kSlotOne));
  }
  passes.push_back(direct_pass(view, tiles_x, tiles_y));
  return passes;
}

bool focus_blur_compute(SkSurface& output, const FocusBlurInputs& inputs, FocusBlurLayout layout,
                        std::shared_ptr<BufferComputeStore> store) {
  static const BufferComputeProgram program{"Focus Blur", kFocusBlurSpirv, sizeof(kFocusBlurSpirv),
                                            sizeof(FocusBlurDispatch) / 4};
  static const BufferComputeProgram gather{"Focus Blur Gather", kFocusBlurGatherSpirv, sizeof(kFocusBlurGatherSpirv),
                                           sizeof(FocusBlurDispatch) / 4};
  const bool scene = layout.store_bytes > 0;
  if (!inputs.beauty || !inputs.depth || (scene && (!store || store->bytes() < layout.store_bytes))) {
    return false;
  }
  auto& d = layout.dispatch;
  BufferComputeJob job;
  job.program = &program;
  job.constants.resize(sizeof(FocusBlurDispatch) / 4);
  std::memcpy(job.constants.data(), &d, sizeof(d));
  job.phase_word = offsetof(FocusBlurDispatch, phase) / 4;
  job.input_bottom_up_word = offsetof(FocusBlurDispatch, input_bottom_up) / 4;
  job.width = d.width;
  job.height = d.height;
  job.pitch = d.pitch;
  job.output = d.output_offset;
  job.bytes = layout.job_bytes;
  job.inputs.push_back({inputs.depth, d.depth_offset, d.pitch, offsetof(FocusBlurDispatch, depth_bottom_up) / 4});
  if ((d.lens_maps & kFocusBlurLensMaps) != 0) {
    if (!inputs.lens_a || !inputs.lens_b) {
      return false;
    }
    job.inputs.push_back({inputs.lens_a, d.lens_offset, layout.lens_pitch, offsetof(FocusBlurDispatch, lens_bottom_up) / 4});
    job.inputs.push_back({inputs.lens_b, layout.lens_b_offset, layout.lens_pitch, offsetof(FocusBlurDispatch, lens_b_bottom_up) / 4});
  }
  if ((d.lens_maps & kFocusBlurIrisMap) != 0) {
    if (!inputs.iris) {
      return false;
    }
    // Lens maps come from one kind of surface, so it shares map B's orientation word.
    job.inputs.push_back({inputs.iris, layout.iris_offset, layout.lens_pitch, offsetof(FocusBlurDispatch, lens_b_bottom_up) / 4});
  }
  if ((d.lens_maps & kFocusBlurApertureMap) != 0) {
    if (!inputs.aperture) {
      return false;
    }
    job.inputs.push_back({inputs.aperture, layout.aperture_offset, kFocusBlurApertureRowBytes, offsetof(FocusBlurDispatch, lens_b_bottom_up) / 4});
  }
  job.store = scene ? std::move(store) : nullptr;
  job.passes = focus_blur_passes(d, scene);
  if (d.view == static_cast<std::uint32_t>(FocusBlurComputeView::result)) {
    if (!scene) {
      return false;
    }
    job.passes.back().program = &gather;
  }
  return run_buffer_compute(output, inputs.beauty, std::move(job));
}

}  // namespace vecto::renderer::detail
