#pragma once
#include "scene.hpp"

namespace vecto::solid {
// One suspended traversal, in world metres. A negative limit marks an empty slot.
struct RayQuery {
  Vec3 origin{},direction{};float limit{-1};
  // Binary visibility only: the caller must not consume distance/material data.
  bool opaque_visibility{};
  std::uint8_t visibility_mask{kVisibilityPhysical};
  unsigned primary_slot{~0u}, primary_count{};
};
// A primary walk's crossing query (primary_slot set) that crosses nothing ends the walk.
#if defined(__CUDACC__)
__host__ __device__
#endif
inline bool primary_walk_ends(const RayQuery& query,const Hit& hit) {
  return hit.triangle==~0u || !(query.limit>0);
}
}
