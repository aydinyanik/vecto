#pragma once
#include "render.hpp"
#include "primary_replay.hpp"

namespace vecto::solid {
// Movable accumulation only. Embree, the CPU team, denoiser device and scratch
// belong to the renderer and are shared by all selected films.
struct CpuFilmState {
  RayCamera camera{};
  PreviewOutput output{};
  unsigned width{}, height{}, sample{}, divisor{1};
  RenderResult film, filtered_result;
  AdaptiveSampling sampling;
  std::vector<AdaptiveMoments> moments;
  std::vector<unsigned> active_pixels;
  bool prepared_sample{};
  std::uint64_t pixel_samples{};
  std::vector<DisplayPixel> display, filtered_display;
  std::size_t saved_next_pixel{};
  bool denoised_valid{};
  bool denoise{true}; // Guides and the filtered result/display are reserved and accumulated.
  bool replay_complete{true};
  std::vector<PrimaryReplaySample> replay;
  std::shared_ptr<const PrimaryRegionInput> resolved_prefix;
  std::shared_ptr<RenderBudget::Reservation> reservation;
  void resolve_prefix(const PrimaryRegionInput&);
  [[nodiscard]] std::size_t bytes() const noexcept;
};
}  // namespace vecto::solid
