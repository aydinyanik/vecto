#pragma once
#include "scene.hpp"
#include "vecto/core/blend_mode.hpp"
#include <cstdint>
#include <vector>

namespace vecto::solid {
enum class PrimaryOperation : std::uint8_t { surface, artwork, receiver };
struct PrimaryContribution final {
  unsigned pixel{}, sample{};
  float camera_depth{};
  std::uint32_t paint_tie{}, participant{~0u};
  PrimaryOperation operation{PrimaryOperation::surface};
  Pixel radiance;
  float opacity{1};
  core::BlendMode blend{core::BlendMode::normal};
  std::uint32_t receiver_payload{~0u};
  DenoiserGuide guide;
};
struct PrimaryReceiverContribution final {
  unsigned pixel{}, sample{};
  std::uint64_t prefix_revision{};
  ReceiverLighting lighting;
  bool shadows_on_transparent{};
};
struct PrimaryContributionBatch final {
  unsigned first_pixel{}, pixel_count{}, first_sample{}, sample_count{};
  std::vector<PrimaryContribution> records;
  std::vector<PrimaryReceiverContribution> receivers;
  std::vector<unsigned> offsets, counts;
  bool overflow{};
};
struct ResolvedPrimarySample final {
  Pixel color, artwork, residual;
  DenoiserGuide guide;
};
// One arena is reused for a bounded tile; retries never change sample addresses.
inline constexpr std::size_t kPrimaryArenaBytes=32u*1024u*1024u;
}
