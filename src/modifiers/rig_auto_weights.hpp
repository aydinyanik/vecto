#pragma once
#include "coverage_lattice.hpp"
#include "vecto/core/canonical_path.hpp"
#include "vecto/core/paint_field.hpp"

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace vecto::core {

// Rest artwork of one bound part, in the binding's space.
using RigWeightSource = CoverageSource;
struct RigWeightBone final {
  Point origin, tip;
};
struct RigAutoWeights final {
  std::vector<PaintFieldGrid> bones;  // one per Bone
  PaintFieldGrid coverage;            // 1 where the artwork covers the lattice
  std::string problem;
};

// Automatic weights: each Bone's heat diffuses through the part's coverage (fill,
// stroke and alpha) from its nearest Bones, measured inside the artwork, so weight
// never jumps a gap to a neighbouring limb. At most four Bones keep weight per
// sample. The grids cover the artwork plus a margin.
[[nodiscard]] RigAutoWeights compute_rig_auto_weights(const RigWeightSource& source,
                                                      std::span<const RigWeightBone> bones);
}  // namespace vecto::core
