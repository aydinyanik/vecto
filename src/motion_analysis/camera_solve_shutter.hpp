#pragma once
// Rolling shutter and in-camera stabilization detection (TRACK-003 T3a-2; motion-tracking.md 12.4).
// Diagnostic only: the solve is never corrected for them, but a result whose residuals carry their
// signature says so with the affected range.
// - Rolling shutter: a row read at a later time sees a moving feature displaced along its image
//   motion in proportion to the row's position. A steady motion shears every frame alike and the
//   reconstruction absorbs it as scene geometry, so the residuals are regressed on (the change of a
//   track's image velocity from its own mean) x
//   (row, or column for a sensor read across the displayed frame); the slope is the readout time
//   across the frame in frames, its sigma a delete-a-block jackknife over time blocks of frames.
// - In-camera stabilization / digital zoom: each frame's radial residual scale (a per-frame focal
//   change the solve's single focal length cannot follow) jumps between frames far beyond its noise.
#include "camera_solve_model.hpp"

namespace vecto::motion_analysis {
inline constexpr double kReadoutMin = .05;      // readout below this (frames) is not reported
inline constexpr double kReadoutSignificance = 3; // |readout| >= 3 jackknife sigma
inline constexpr double kReadoutShare = .03;    // and it explains at least 3 % of the residual variance
inline constexpr double kScaleJitter = 3;        // per-frame scale jumps at least 3x their noise
// Fills the readout / scale-jitter diagnostics of `result.solve` and, when suspected, the affected
// cameras.
void check_shutter(core::CameraSolveResult& result, const Reconstruction&, const SolveData&);
} // namespace vecto::motion_analysis
