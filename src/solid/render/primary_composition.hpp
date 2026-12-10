#pragma once
#include "primary_contribution.hpp"
#include "ray_camera_view.hpp"
#include "render_identity.hpp"
#include "vecto/core/layer_3d_scene.hpp"
#include <span>

namespace vecto::solid {
struct SolidGather;
struct RenderResult;
struct PrimaryParticipant final {
  core::Layer3DParticipantId id;
  std::uint32_t region{~0u}, paint_tie{};
  float opacity{1};
  core::BlendMode blend{core::BlendMode::normal};
  friend bool operator==(const PrimaryParticipant&,const PrimaryParticipant&)=default;
};
struct PrimaryCompositionProgram final {
  core::Layer3DKey layer;
  std::vector<core::Layer3DRegion> regions;
  std::vector<PrimaryParticipant> participants;
  core::BlendModeSpace blend_space{core::BlendModeSpace::perceptual};
  core::RenderingSpace rendering_space{core::RenderingSpace::acescg};
};
struct PrimaryRegionInput final {
  core::Layer3DRegionId id;
  std::uint64_t generation{}, retirement{}, session{}, artwork_revision{}, program_revision{}, prefix_revision{};
  std::shared_ptr<const CanvasTexture> prefix;
  // Prefix below the active isolated accumulator. Receiver lookup may see it;
  // the replacement contains only local paint/corrections, never this backdrop.
  std::shared_ptr<const CanvasTexture> receiver_backdrop;
  FilmMapping mapping;
  unsigned width{}, height{}, sample_target{1};
  std::shared_ptr<const PrimaryCompositionProgram> program;
  core::Layer3DRegionKey key{};
  std::uint64_t film_epoch{};
  CompositionDependencies dependencies{};
};
struct PrimaryRegionResult final {
  PrimaryRegionInput input;
  std::shared_ptr<const RenderResult> film;
  std::vector<Pixel> pixels; // Working-space complete prefix replacement, never SrcOver.
  bool complete{};
};
[[nodiscard]] PrimaryCompositionProgram compile_primary_composition(const core::Layer3DScope&,const SolidGather&);
[[nodiscard]] core::Layer3DRegionKey primary_region_key(const PrimaryCompositionProgram&, std::size_t region);
[[nodiscard]] ResolvedPrimarySample resolve_primary_sample(const PrimaryRegionInput&,
    std::span<const PrimaryContribution>,std::span<const PrimaryReceiverContribution>);
void accumulate_resolved_primary_sample(RenderResult&,unsigned pixel,const ResolvedPrimarySample&);
}
