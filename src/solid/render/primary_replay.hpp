#pragma once
#include "primary_contribution.hpp"
#include "render_budget.hpp"
#include <span>

namespace vecto::solid {
struct PrimaryRegionInput;
struct RenderResult;
[[nodiscard]] std::size_t primary_replay_bytes(unsigned pixels,unsigned slots);
struct PrimaryReplaySample final {
  std::shared_ptr<RenderBudget::Reservation> reservation;
  unsigned capacity{};
  std::vector<PrimaryContribution> records;
  std::vector<PrimaryReceiverContribution> receivers;
  // A committed zero-crossing path is distinct from an unvisited pixel.
  std::vector<unsigned> counts,receiver_counts,committed;
  PrimaryReplaySample(unsigned pixels,unsigned capacity,const std::shared_ptr<RenderBudget>&);
  void store(unsigned pixel,std::span<const PrimaryContribution>,std::span<const PrimaryReceiverContribution>);
};
[[nodiscard]] Pixel primary_prefix_pixel(const CanvasTexture*,unsigned pixel,unsigned width,unsigned height);
[[nodiscard]] ResolvedPrimarySample replay_primary_pixel(const PrimaryRegionInput&,unsigned pixel,unsigned width,
    unsigned height,std::span<const PrimaryContribution>,std::span<const PrimaryReceiverContribution>);
}
