#include "path_tracer_layer_state.hpp"
#ifdef VECTO_HAS_SOLID_RENDER
#include <algorithm>
#include <limits>
#include <stdexcept>
namespace vecto::ui::windows {
std::size_t layer_body_reservation(const core::Layer3DScope& scope, unsigned width, unsigned height) {
  std::size_t depth{}, maximum{};
  for (const auto& command : scope.body_program) {
    if (command.operation == core::Layer3DPaintOperation::enter_scope) maximum = std::max(maximum, ++depth);
    else if (command.operation == core::Layer3DPaintOperation::leave_scope && depth) --depth;
  }
  // Visible/receiver prefixes, replacement images and an in-flight replacement
  // are pinned across regional updates. Include both shown and newly staged bodies.
  const auto images = 4 + maximum * 2 + scope.regions.size() * 8;
  const auto pixels = std::uint64_t(width) * height;
  if (pixels > std::numeric_limits<std::size_t>::max() / 8 / images)
    throw std::runtime_error("3D Layer body extent exceeds the shared canvas budget");
  return static_cast<std::size_t>(pixels) * 8 * images;
}

bool same_view(const PathTracerController::View& a, const PathTracerController::View& b) noexcept {
  return a.artboard==b.artboard && a.camera.lens==b.camera.lens && a.camera.world_to_view==b.camera.world_to_view &&
      a.camera.width==b.camera.width && a.camera.height==b.camera.height && a.camera.clip_depth==b.camera.clip_depth &&
      a.board_to_world==b.board_to_world && a.projection.scale==b.projection.scale &&
      a.projection.offset.x==b.projection.offset.x && a.projection.offset.y==b.projection.offset.y &&
      a.projection.device_scale==b.projection.device_scale &&
      a.physical_width==b.physical_width && a.physical_height==b.physical_height;
}

bool same_layer_transport(const core::Layer3DRevisions& a, const core::Layer3DRevisions& b) noexcept {
  return a.membership == b.membership && a.geometry == b.geometry && a.transport == b.transport && a.artwork == b.artwork;
}
bool same_region_request(const solid::PrimaryRegionInput& a, const solid::PrimaryRegionInput& b) noexcept {
  return a.key == b.key && a.generation == b.generation && a.retirement == b.retirement && a.session == b.session &&
      a.film_epoch == b.film_epoch && a.mapping == b.mapping && a.dependencies == b.dependencies &&
      a.prefix_revision == b.prefix_revision && a.width == b.width && a.height == b.height;
}
bool matches_region_completion(const PathTracerLayerState& state, const solid::SolidFrameCompletion& completion) noexcept {
  if (!completion.identity || completion.generation != state.generation || completion.retirement != state.retirement ||
      completion.identity->film.epoch != state.film_epoch || state.suspended) return false;
  const auto region = state.regions.find(completion.identity->film.region);
  return region != state.regions.end() && region->second.requested &&
      region->second.request.session == completion.session &&
      region->second.request.dependencies == completion.identity->composition;
}
} // namespace vecto::ui::windows
#endif
