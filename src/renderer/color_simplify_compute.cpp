#include "color_simplify_compute.hpp"
#include "buffer_compute.hpp"
#include "color_simplify_shader_data.hpp"
#include "skia_working_color.hpp"
#include "vecto/core/color_simplify.hpp"
#include <bit>
#include <cstddef>
#include <cstring>
#include <limits>
namespace vecto::renderer::detail {
ColorSimplifyDispatch color_simplify_dispatch(int width, int height, double scale,
    const core::ColorSimplifySettings& settings) {
  if (width <= 0 || height <= 0) return {};
  const auto count64 = std::uint64_t(width) * std::uint64_t(height);
  constexpr auto maximum = std::uint64_t(std::numeric_limits<std::uint32_t>::max());
  // Every pixel needs two F16 colors and seven 32-bit scratch words.
  if (count64 > maximum / 44) return {};
  const auto pitch64 = (std::uint64_t(width) * 8 + 255) & ~std::uint64_t{255};
  const auto input_bytes = pitch64 * std::uint64_t(height);
  const auto control64 = input_bytes + 28 * count64;
  const auto output64 = (control64 + 12 * 65 + 511) & ~std::uint64_t{511};
  // Shader byte addresses are uint32, including addresses within the output.
  if (output64 + input_bytes > maximum) return {};
  ColorSimplifyDispatch p;
  p.width=static_cast<std::uint32_t>(width); p.height=static_cast<std::uint32_t>(height);
  p.pitch=(p.width*8+255)&~255U;
  const auto count=p.width*p.height;
  p.parents=p.pitch*p.height; p.stats=p.parents+4*count;
  p.distances=p.stats+16*count; p.neighbors=p.distances+4*count;
  p.control=p.neighbors+4*count;
  p.output=(p.control+12*65+511)&~511U;
  p.minimum_area=static_cast<float>(settings.minimum_region_size*scale*scale);
  p.tolerance=static_cast<float>(settings.merge_tolerance);
  p.lightness=static_cast<float>(settings.lightness); p.chroma=static_cast<float>(settings.chroma);
  p.outline_width=static_cast<float>(settings.outline_width*scale);
  const auto c=working_color(settings.outline_color);
  p.outline_r=c.fR; p.outline_g=c.fG; p.outline_b=c.fB; p.outline_a=c.fA;
  p.output_mode=static_cast<std::uint32_t>(settings.output) |
      (settings.mode==core::ColorSimplifyMode::smooth ? 256U : 0U);
  return p;
}
std::vector<std::uint32_t> color_simplify_phases(const ColorSimplifyDispatch& p) {
  std::vector<std::uint32_t> phases{1,2,3,4};
  // Each surviving undersized component absorbs at least one other component
  // per round, unless isolated by transparency. Log2(N) rounds exhaust the graph;
  // rounds after one that attaches nothing return at once on the GPU.
  if (p.minimum_area>0) for (std::uint32_t round=0;round<std::bit_width(p.width*p.height);++round)
    for (const std::uint32_t step:{5U,6U,7U,10U,11U}) phases.push_back(step | round<<4);
  phases.push_back(8);
  return phases;
}
bool color_simplify_compute(SkSurface& output, const sk_sp<SkImage>& input, ColorSimplifyDispatch params) {
  if (params.width == 0 || params.height == 0) return false;
  static const BufferComputeProgram program{"Color Simplify",kColorSimplifySpirv,sizeof(kColorSimplifySpirv),
      sizeof(ColorSimplifyDispatch)/4};
  BufferComputeJob job; job.program=&program;
  job.constants.resize(sizeof(params)/4); std::memcpy(job.constants.data(),&params,sizeof(params));
  job.phase_word=offsetof(ColorSimplifyDispatch,phase)/4;
  job.input_bottom_up_word=offsetof(ColorSimplifyDispatch,input_bottom_up)/4;
  job.width=params.width; job.height=params.height; job.pitch=params.pitch;
  job.output=params.output; job.bytes=params.bytes();
  // One group per 16x16 tile.
  const auto tiles_x=(params.width+15)/16, tiles_y=(params.height+15)/16;
  for (const auto phase:color_simplify_phases(params)) {
    // Merge rounds run on group counts written by the previous round's attach step.
    const auto step=phase&15, round=phase>>4;
    const auto slot=step>=10 ? round+1 : step>=5 && step<=7 && round>0 ? round : 0U;
    job.passes.push_back({phase,tiles_x,tiles_y,slot ? std::int64_t(params.control)+12*slot : -1});
  }
  return run_buffer_compute(output,input,std::move(job));
}
}
