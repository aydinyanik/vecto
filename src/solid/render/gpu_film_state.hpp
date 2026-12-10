#pragma once
#include "optix_launch.hpp"
#include "cuda_buffer.hpp"
#include "gpu_primary_replay.hpp"

namespace vecto::solid {
// Accumulation storage only; the renderer owns the shared context, acceleration,
// pipeline, denoiser and wavefront execution scratch. Also the active Impl base.
struct GpuFilmState {
  LaunchParams params{};
  Buffer film, receiver, display, sample_counts, moments, artwork_film, positive_residual;
  Buffer guide_film, guides, denoiser_input, denoised, denoised_receiver;
  std::uint64_t pixel_samples{};
  SamplingProgress sampling_progress{};
  unsigned samples{}, capacity_width{}, capacity_height{};
  bool denoised_valid{};
  bool denoise{true}; // Guides, filter images and denoise-only primary/receiver passes are allocated.
  bool replay_complete{true};
  std::vector<GpuPrimaryReplay> replay;
  std::shared_ptr<const PrimaryRegionInput> resolved_prefix;
  std::shared_ptr<RenderBudget::Reservation> reservation;
  [[nodiscard]] std::size_t bytes() const noexcept;
};
// Restoring a film must preserve the selected scene's current device pointers.
void copy_gpu_scene_parameters(LaunchParams& destination, const LaunchParams& source);
}  // namespace vecto::solid
