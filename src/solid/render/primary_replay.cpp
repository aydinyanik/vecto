#include "primary_replay.hpp"
#include "primary_composition.hpp"
#include "primary_resolve.hpp"
#include <algorithm>
#include <limits>

namespace vecto::solid {
std::size_t primary_replay_bytes(unsigned pixels,unsigned slots) {
  const auto stride=std::size_t(std::max(1u,slots))*(sizeof(PrimaryContribution)+sizeof(PrimaryReceiverContribution))+3*sizeof(unsigned);
  if (pixels>std::numeric_limits<std::size_t>::max()/stride) throw RenderBudgetExceeded{};
  return pixels*stride;
}
PrimaryReplaySample::PrimaryReplaySample(unsigned pixels,unsigned slots,const std::shared_ptr<RenderBudget>& budget)
    : capacity(std::max(1u,slots)) {
  reservation=budget->reserve(RenderAllocation::replay,primary_replay_bytes(pixels,capacity));
  records.resize(std::size_t(pixels)*capacity);receivers.resize(records.size());
  counts.resize(pixels);receiver_counts.resize(pixels);committed.resize(pixels);
}
void PrimaryReplaySample::store(unsigned pixel,std::span<const PrimaryContribution> incoming,
    std::span<const PrimaryReceiverContribution> lighting) {
  if (incoming.size()>capacity || lighting.size()>capacity) throw std::runtime_error("Primary replay capacity mismatch");
  const auto offset=std::size_t(pixel)*capacity;
  std::copy(incoming.begin(),incoming.end(),records.begin()+std::ptrdiff_t(offset));
  std::copy(lighting.begin(),lighting.end(),receivers.begin()+std::ptrdiff_t(offset));
  counts[pixel]=unsigned(incoming.size());receiver_counts[pixel]=unsigned(lighting.size());committed[pixel]=1;
}
Pixel primary_prefix_pixel(const CanvasTexture* texture,unsigned pixel,unsigned width,unsigned height) {
  if (!texture || texture->pixels.empty()) return {};
  const auto x=std::min(texture->width-1,(pixel%width)*texture->width/width);
  const auto y=std::min(texture->height-1,(pixel/width)*texture->height/height);
  return texture->pixels[std::size_t(y)*texture->width+x];
}
ResolvedPrimarySample replay_primary_pixel(const PrimaryRegionInput& input,unsigned pixel,unsigned width,unsigned height,
    std::span<const PrimaryContribution> records,std::span<const PrimaryReceiverContribution> receivers) {
  std::vector<PrimaryContribution> sorted(records.begin(),records.end());
  return resolve_primary_records(primary_prefix_pixel(input.prefix.get(),pixel,width,height),sorted.data(),unsigned(sorted.size()),
      receivers.data(),unsigned(receivers.size()),input.program->blend_space,
      color::rgb_transform(color::rendering_rgb_space(input.program->rendering_space),color::LinearRgbSpace::rec709),
      color::rgb_transform(color::LinearRgbSpace::rec709,color::rendering_rgb_space(input.program->rendering_space)),
      primary_prefix_pixel(input.receiver_backdrop.get(),pixel,width,height));
}
}
