#pragma once
// Morph contour topology changes: contours present in only some stops
// (docs/features/shape-tween.md section 3, Sub-curve changes).

#include "vecto/core/canonical_path.hpp"

#include <cstddef>
#include <optional>
#include <vector>

namespace vecto::core {

// One contour across the Morph stops; a missing stop grows it from a point.
struct MorphContourTrack final {
  int role{};
  std::optional<std::size_t> parent;
  std::vector<std::optional<CanonicalPath>> stops;
  // Split strokes keep their direction: their joint end must meet the joint.
  bool oriented{};
};

// An open stroke missing from some stops that starts near an end of a stroke present
// in every stop peels off that end instead of growing from a point.
void morph_split_strokes(std::vector<MorphContourTrack>& tracks);

// Joins the `allowed` closed contours missing from some stops to their container
// (or the nearest piece) through zero-width bridges, and removes their tracks.
void morph_bridge_unmatched(std::vector<MorphContourTrack>& tracks, const std::vector<CanonicalPath>& sources,
                            const std::vector<bool>& allowed);

// Crossings in sampled in-betweens of compiled stops: an outline folding over itself
// or two outlines crossing.
[[nodiscard]] std::size_t morph_crossings(const std::vector<CanonicalPath>& stops);

// Mean squared travel of every point between consecutive stops, relative to the
// drawing size.
[[nodiscard]] double morph_travel(const std::vector<CanonicalPath>& stops);

}  // namespace vecto::core
