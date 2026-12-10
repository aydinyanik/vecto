#include "particles_3d_surface_bake.hpp"

#include <algorithm>
#include <array>

namespace vecto::renderer::particles3d {
namespace {

// Bake stages (surfacebake.comp, push capacity.w).
enum Stage : std::uint32_t { kPose, kClear, kNearBand, kNearest, kCrossings, kFlood, kRows, kFinish };

constexpr std::uint32_t kGroupSize = 256;
constexpr std::uint32_t kMaximumGroups = 65535;

// A rig section field (particles_3d_surface_rig.hpp) of the CPU copy of a posable grid.
std::uint32_t rig_field(const core::Particle3DSurfaceGrid& grid, std::uint32_t field) {
  return grid.words.at(grid.words.at(14) - grid.gap_words + field);
}

} // namespace

bool append_surface_bakes(std::vector<std::uint32_t>& table, const core::Particle3DCoordinateFrame& step,
    std::vector<std::pair<std::size_t, std::shared_ptr<const core::Particle3DSurfaceGrid>>>& references,
    std::vector<SurfaceBake>& bakes, std::size_t limit_words) {
  const auto append = [&](const auto& records) {
    for (const auto& record : records)
      for (const auto& surface : record.surfaces) {
        if (!surface.pose || !surface.grid) continue;
        // Avoid and Follow Surface share one grid at the same Resolution: one bake.
        if (std::ranges::any_of(bakes, [&](const SurfaceBake& bake) { return bake.grid == surface.grid.get(); })) continue;
        const auto& words = surface.pose->words;
        if (words.size() >= limit_words || table.size() > limit_words - words.size() - 1) return false;
        bakes.push_back({std::uint32_t(table.size()), surface.grid.get(), surface.pose.get()});
        references.push_back({table.size(), surface.grid});
        table.push_back(0);
        table.insert(table.end(), words.begin(), words.end());
      }
    return true;
  };
  return append(step.fields.avoids()) && append(step.fields.surface_follows());
}

bool record_surface_bakes(VkCommandBuffer command, VkPipeline pipeline, SimulationPush push_constants,
    std::span<const SurfaceBake> bakes,
    std::vector<std::pair<const core::Particle3DSurfaceGrid*, const core::Particle3DSurfacePose*>>& baked,
    const std::function<void(VkPipeline, const SimulationPush&)>& push, const std::function<void()>& barrier) {
  for (const auto& bake : bakes) {
    auto held = std::ranges::find(baked, bake.grid, &std::pair<const core::Particle3DSurfaceGrid*,
        const core::Particle3DSurfacePose*>::first);
    if (held != baked.end() && held->second == bake.pose) continue;
    if (held == baked.end()) held = baked.insert(baked.end(), {bake.grid, nullptr});
    held->second = bake.pose;

    const auto& words = bake.pose->words;
    const std::array<std::uint32_t, 3> size{words[0], words[1], words[2]};
    const bool closed = words[7] != 0;
    const auto points = std::uint64_t(size[0]) * size[1] * size[2];
    const auto vertices = rig_field(*bake.grid, 0), triangles = rig_field(*bake.grid, 1);
    auto constants = push_constants;
    constants.ids = {bake.entry, 0, 0, 0};
    const auto stage = [&](Stage which, std::uint64_t threads) {
      const auto groups = (threads + kGroupSize - 1) / kGroupSize;
      if (groups > kMaximumGroups) return false;
      constants.capacity[3] = which;
      push(pipeline, constants);
      if (groups) vkCmdDispatch(command, std::uint32_t(groups), 1, 1);
      barrier();
      return true;
    };
    if (!stage(kPose, std::max<std::uint32_t>(vertices, 14)) || !stage(kClear, points) || !stage(kNearBand, triangles) ||
        !stage(kNearest, triangles))
      return false;
    if (closed && !stage(kCrossings, triangles)) return false;
    // Jump flood from half the longest side down to one point, and one more pass of one.
    std::uint32_t jump = 1;
    while (jump * 2 < std::max({size[0], size[1], size[2]})) jump *= 2;
    std::uint32_t from = 0;
    for (bool extra = true;; ) {
      constants.ids[1] = jump;
      constants.ids[2] = from;
      if (!stage(kFlood, points)) return false;
      from = 1 - from;
      if (jump > 1) jump /= 2;
      else if (extra) extra = false;
      else break;
    }
    if (closed && !stage(kRows, std::uint64_t(size[1]) * size[2])) return false;
    constants.ids[1] = 0;
    constants.ids[2] = from;
    if (!stage(kFinish, points)) return false;
  }
  return true;
}

} // namespace vecto::renderer::particles3d
