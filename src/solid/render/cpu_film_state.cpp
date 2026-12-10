#include "cpu_film_state.hpp"
#include "primary_composition.hpp"
#include "color.hpp"
#include <algorithm>

namespace vecto::solid {
void CpuFilmState::resolve_prefix(const PrimaryRegionInput& input) {
  if (replay.empty()) return;
  std::fill(film.color.begin(),film.color.end(),Pixel{});
  std::fill(film.artwork.begin(),film.artwork.end(),Pixel{});
  std::fill(film.guides.begin(),film.guides.end(),DenoiserGuide{});
  std::fill(film.sample_counts.begin(),film.sample_counts.end(),0u);
  std::fill(moments.begin(),moments.end(),AdaptiveMoments{});
  for (const auto& batch:replay) for (unsigned pixel=0;pixel<film.color.size();++pixel) {
    if (!batch.committed[pixel]) continue;
    const auto offset=std::size_t(pixel)*batch.capacity;
    const auto value=replay_primary_pixel(input,pixel,width,height,
        {batch.records.data()+offset,batch.counts[pixel]},
        {batch.receivers.data()+offset,batch.receiver_counts[pixel]});
    if (!moments.empty()) observe_sample(moments[pixel],sampling,film.color[pixel],value.color,
        film.sample_counts[pixel]+1,nullptr,nullptr);
    accumulate_resolved_primary_sample(film,pixel,value);
  }
  const auto matrix=rendering_to_rec709(film.rendering_space);
  for (unsigned pixel=0;pixel<film.color.size();++pixel)
    display[pixel]=display_pixel(film.color[pixel],std::max(1u,film.sample_counts[pixel]),matrix);
  if (!prepared_sample) {
    active_pixels.clear();
    for (unsigned pixel=0;pixel<film.color.size();++pixel)
      if (sampling.noise_threshold<=0 || sampling_active(moments.data(),pixel,width,height)) active_pixels.push_back(pixel);
  }
  denoised_valid=false;filtered_result={};
}
std::size_t CpuFilmState::bytes() const noexcept {
  const auto result_bytes = [](const RenderResult& result) {
    return (result.color.capacity() + result.artwork.capacity()) * sizeof(Pixel) +
        result.receiver.capacity() * sizeof(ReceiverLighting) + result.guides.capacity() * sizeof(DenoiserGuide) +
        result.sample_counts.capacity() * sizeof(unsigned);
  };
  std::size_t retained{};
  for (const auto& batch:replay) retained+=batch.reservation->bytes;
  return retained + result_bytes(film) + result_bytes(filtered_result) +
      (display.capacity() + filtered_display.capacity()) * sizeof(DisplayPixel) +
      active_pixels.capacity() * sizeof(unsigned) + moments.capacity() * sizeof(AdaptiveMoments);
}
}  // namespace vecto::solid
