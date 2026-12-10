#include "primary_composition.hpp"
#include "primary_resolve.hpp"
#include "primary_replay.hpp"
#include "solid_frame_gather.hpp"
#include "render.hpp"
#include <algorithm>
#include <stdexcept>

namespace vecto::solid {
core::Layer3DRegionKey primary_region_key(const PrimaryCompositionProgram& program, std::size_t index) {
  if (index >= program.regions.size()) throw std::invalid_argument("Primary region is outside its program");
  auto key = program.regions[index].key;
  key.kind = program.regions[index].kind;
  key.participants.clear();
  for (const auto p : program.regions[index].primary_participants) {
    if (p >= program.participants.size()) throw std::invalid_argument("Primary participant is outside its program");
    key.participants.push_back(program.participants[p].id);
  }
  return key;
}
PrimaryCompositionProgram compile_primary_composition(const core::Layer3DScope& layer,const SolidGather& gather) {
  if (!gather.layer || *gather.layer!=layer.key) throw std::runtime_error("Primary program belongs to another layer");
  PrimaryCompositionProgram result{layer.key,layer.regions,{},gather.blend_space};
  result.rendering_space=gather.rendering_space;
  result.participants=gather.primary_participants;
  return result;
}
ResolvedPrimarySample resolve_primary_sample(const PrimaryRegionInput& input,
    std::span<const PrimaryContribution> contributions,std::span<const PrimaryReceiverContribution> receivers) {
  if (!input.program || input.program->layer!=input.id.layer || input.program_revision!=input.id.program_revision)
    throw std::runtime_error("Primary region identity does not match its program");
  if (contributions.size()*sizeof(PrimaryContribution)>kPrimaryArenaBytes)
    throw std::runtime_error("One pixel/sample exceeds the 3D contribution budget; simplify overlapping objects");
  std::vector<PrimaryContribution> sorted(contributions.begin(),contributions.end());
  const auto pixel=sorted.empty() ? 0u : sorted.front().pixel;
  const auto sample=sorted.empty() ? 0u : sorted.front().sample;
  for (const auto& record:sorted)
    if (record.pixel!=pixel || record.sample!=sample) throw std::runtime_error("Mixed primary pixel/sample records");
  for (const auto& receiver:receivers)
    if (receiver.pixel!=pixel || receiver.sample!=sample || receiver.prefix_revision!=input.prefix_revision)
      throw std::runtime_error("Obsolete primary receiver prefix");
  Pixel prefix;
  if (input.prefix && pixel<input.prefix->pixels.size()) prefix=input.prefix->pixels[pixel];
  return resolve_primary_records(prefix,sorted.data(),unsigned(sorted.size()),receivers.data(),
      unsigned(receivers.size()),input.program->blend_space,
      color::rgb_transform(color::rendering_rgb_space(input.program->rendering_space),color::LinearRgbSpace::rec709),
      color::rgb_transform(color::LinearRgbSpace::rec709,color::rendering_rgb_space(input.program->rendering_space)),
      primary_prefix_pixel(input.receiver_backdrop.get(),pixel,input.width,input.height));
}
void accumulate_resolved_primary_sample(RenderResult& film,unsigned pixel,const ResolvedPrimarySample& sample) {
  // Guides are empty when the film does not denoise.
  if (pixel>=film.color.size() || film.artwork.size()!=film.color.size() ||
      (!film.guides.empty() && film.guides.size()!=film.color.size()) ||
      film.sample_counts.size()!=film.color.size()) throw std::runtime_error("Primary film storage is incomplete");
  auto& value=film.color[pixel];auto& artwork=film.artwork[pixel];
  value.r+=sample.color.r;value.g+=sample.color.g;value.b+=sample.color.b;value.a+=sample.color.a;
  artwork.r+=sample.artwork.r;artwork.g+=sample.artwork.g;artwork.b+=sample.artwork.b;artwork.a+=sample.artwork.a;
  if (!film.guides.empty()) {
    auto& guide=film.guides[pixel];
    guide.albedo.x+=sample.guide.albedo.x;guide.albedo.y+=sample.guide.albedo.y;guide.albedo.z+=sample.guide.albedo.z;
    guide.normal.x+=sample.guide.normal.x;guide.normal.y+=sample.guide.normal.y;guide.normal.z+=sample.guide.normal.z;
  }
  ++film.sample_counts[pixel];
}
}
