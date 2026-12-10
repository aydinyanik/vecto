#pragma once

#include "vecto/core/canonical_path.hpp"
#include "vecto/geometry/generate.hpp"

#include <span>

namespace vecto::geometry {

// Carries the sets of `sources` onto `output`, geometry rebuilt from them (offset,
// outlined, resampled, mirrored, extended or bevelled), so modifiers above can still
// read sets published lower down. Each output anchor takes the segment sets of the
// nearest source segment; each source anchor in a point set (selection_marks_points)
// marks the nearest output anchor. Sets owned by `skip` (the modifier's own outputs)
// are not carried. Costs nothing when no source carries a set.
void transfer_sets(std::span<const core::CanonicalPath* const> sources, core::CanonicalPath& output,
                   const core::Uuid& skip);

// `result` with the sets of `input` carried onto it, for the Generate kinds evaluated
// outside the per-source loop that rebuild geometry: Segmentize, Extend Curve and
// Vertex Bevel by transfer_sets, Symmetry onto its source sector and then every copy.
[[nodiscard]] GenerateResult with_source_sets(const std::vector<core::CanonicalPath>& input, GenerateResult result,
                                              const core::GenerateModifierIntent& intent);

}  // namespace vecto::geometry
