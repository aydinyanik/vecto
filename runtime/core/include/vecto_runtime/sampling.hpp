#pragma once

// Track sampling (runtime/spec/format.md, section "Sampling").

#include "vecto_runtime/character.hpp"

namespace vecto_runtime {

// Progress y in [key value, next key value] for the normalized time u in [0, 1] of a
// bezier interval with control points (x1, y1) and (x2, y2); end points (0, 0), (1, 1).
double bezier_progress(double x1, double y1, double x2, double y2, double u) noexcept;

// Value between two keys at `frame` (a.frame <= frame <= b.frame), using a's
// interpolation.
double interpolate(const KeyRecord& a, const KeyRecord& b, double frame) noexcept;

// Value of a validated track at an action-local frame. Before the first key the first
// key's value holds; after the last key the last key's value holds.
double sample_track(const Character& character, const TrackRecord& track, double frame) noexcept;

// Action-local frame for an unbounded play position: wraps at the duration for a
// looping action, clamps to [0, duration] otherwise.
double action_frame(const ActionRecord& action, double position) noexcept;

}  // namespace vecto_runtime
