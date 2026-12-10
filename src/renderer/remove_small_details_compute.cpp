#include "remove_small_details_compute.hpp"
#include "buffer_compute.hpp"
#include "remove_small_details_shader_data.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/remove_small_details.hpp"
#include <cstddef>
#include <cstring>
#include <limits>

namespace vecto::renderer::detail {
RemoveSmallDetailsDispatch remove_small_details_dispatch(int width, int height, double scale,
    const core::RemoveSmallDetailsSettings& settings) {
  if (width <= 0 || height <= 0) return {};
  constexpr auto limit = std::uint64_t{std::numeric_limits<std::uint32_t>::max()};
  const auto wide_width = static_cast<std::uint64_t>(width);
  const auto wide_height = static_cast<std::uint64_t>(height);
  const auto pitch = (wide_width * 8 + 255) & ~std::uint64_t{255};
  if (pitch > limit) return {};
  const auto labels = pitch * wide_height;
  if (labels > limit) return {};
  const auto count = wide_width * wide_height;
  const bool color = settings.mode == core::RemoveSmallDetailsMode::color;
  const auto classes = labels + 4 * count;
  const auto areas = classes + 4 * count;
  const auto sums = (areas + 8 * count + 15) & ~std::uint64_t{15};
  const auto choices = sums + (color ? 16 * count : 0);
  const auto output = (choices + (color ? 8 * count : 0) + 511) & ~std::uint64_t{511};
  if (output + labels > limit) return {};

  RemoveSmallDetailsDispatch p;
  p.width = static_cast<std::uint32_t>(wide_width);
  p.height = static_cast<std::uint32_t>(wide_height);
  p.pitch = static_cast<std::uint32_t>(pitch);
  p.labels = static_cast<std::uint32_t>(labels);
  p.classes = static_cast<std::uint32_t>(classes);
  p.areas = static_cast<std::uint32_t>(areas);
  p.sums = static_cast<std::uint32_t>(sums);
  p.choices = static_cast<std::uint32_t>(choices);
  p.output = static_cast<std::uint32_t>(output);
  p.mode=color ? 1 : 0;
  p.picked=color && settings.selection==core::RemoveSmallDetailsSelection::picked ? 1 : 0;
  p.target=static_cast<std::uint32_t>(settings.target);
  p.maximum_area=static_cast<float>(settings.maximum_area*scale*scale);
  p.threshold=static_cast<float>(settings.threshold);
  p.tolerance=static_cast<float>(settings.color_tolerance);
  const auto c=working_color(settings.target_color);
  p.target_r=c.fR; p.target_g=c.fG; p.target_b=c.fB;
  return p;
}
std::vector<std::uint32_t> remove_small_details_phases(const RemoveSmallDetailsDispatch& p) {
  std::vector<std::uint32_t> phases{0};
  if (p.mode!=0) {
    phases.insert(phases.end(),{1,2,3,4,7,8});
  } else {
    // Black specks first, then holes in the cleaned ink: relabelling between the
    // passes keeps neighboring small islands of both colors from swapping.
    const auto target=static_cast<core::RemoveSmallDetailsTarget>(p.target);
    if (target!=core::RemoveSmallDetailsTarget::white) phases.insert(phases.end(),{1,2,3,4,5});
    if (target!=core::RemoveSmallDetailsTarget::black) phases.insert(phases.end(),{1,2,3,4,6});
  }
  phases.push_back(9);
  return phases;
}
bool remove_small_details_compute(SkSurface& output, const sk_sp<SkImage>& input,
    const RemoveSmallDetailsDispatch& params) {
  if (params.width == 0 || params.height == 0) return false;
  static const BufferComputeProgram program{"Remove Small Details",kRemoveSmallDetailsSpirv,
      sizeof(kRemoveSmallDetailsSpirv),sizeof(RemoveSmallDetailsDispatch)/4};
  BufferComputeJob job; job.program=&program;
  job.constants.resize(sizeof(params)/4); std::memcpy(job.constants.data(),&params,sizeof(params));
  job.phase_word=offsetof(RemoveSmallDetailsDispatch,phase)/4;
  job.input_bottom_up_word=offsetof(RemoveSmallDetailsDispatch,input_bottom_up)/4;
  job.width=params.width; job.height=params.height; job.pitch=params.pitch;
  job.output=params.output; job.bytes=params.bytes();
  // One group per 16x16 tile.
  const auto tiles_x=(params.width+15)/16, tiles_y=(params.height+15)/16;
  for (const auto phase:remove_small_details_phases(params)) job.passes.push_back({phase,tiles_x,tiles_y});
  return run_buffer_compute(output,input,std::move(job));
}
}
