#pragma once
#include "vecto/core/particles_3d_frame.hpp"
#include "vecto/core/document.hpp"
#include <span>
#include <vector>
namespace vecto::core {
// The enabled Trail objects of `system` at `frame` (particles-3d.md 8.8), in hierarchy
// order. A Trail inside a Particle Group trails the populations of that group and the groups
// nested in it; elsewhere in the system it trails every particle. Recording samples Length and
// Points at each of `ticks`' starts; the look reads `shaping` (`current` with this frame's
// profile and gradient samples applied). `groups` holds each population's group (Particle3DFrame::groups).
[[nodiscard]] std::vector<Particle3DTrail> particle_3d_trails(const Document& current,const Document& shaping,
    const Uuid& system,double frame,double fps,std::span<const Uuid> groups,const ChunkedHistory<Particle3DForceTick>& ticks);
// The enabled Connect objects of `system` at `frame` (particles-3d.md 8.9), in hierarchy
// order, scoped like Trails. Custom Color reads `shaping`.
[[nodiscard]] std::vector<Particle3DConnect> particle_3d_connects(const Document& current,const Document& shaping,
    const Uuid& system,double frame,std::span<const Uuid> groups);
// The enabled Kaleidoscope objects of `system` at `frame` (particles-3d.md 8.10), in hierarchy
// order, scoped like Trails and placed by their world transform in `current`.
[[nodiscard]] std::vector<Particle3DKaleidoscope> particle_3d_kaleidoscopes(const Document& current,
    const Uuid& system,double frame,std::span<const Uuid> groups);
}
