#pragma once
// Perspective stabilization (TRACK-002; docs/features/motion-tracking.md 7, last bullet): the plate
// warp that holds a tracked surface still in perspective. Per frame the surface's corner quad Q (the
// tracker's samples, converted into the footage's local space) is mapped onto a target quad T by
// the homography W = H(Q -> T); the plate's own corners R go to W(R), which a Corner Pin on the
// footage takes in Destinations mode (the Surface Stabilize graph node, node_graph_tracking.hpp).
// - Lock: T is the surface on the Reference Frame, so the surface stays exactly where it is there.
// - Smooth: T is the smoothed corner path (each corner coordinate's local linear fit over the
//   2·Smoothing + 1 source frames of its valid run, stabilize_math.hpp: the same window rule as
//   Stabilize), normalized by the homography that maps its Reference Frame value onto the Reference
//   Frame's surface, so the Reference Frame shows the plate unchanged. Smoothing the corner paths
//   keeps a homography a homography (any four corners define one) and removes the shake of every
//   degree of freedom at once; smoothing the eight homography coefficients instead would weight
//   them by their very different scales and can pass through degenerate maps.
// - Auto Scale: the smallest uniform zoom about the plate's centre with which every corrected plate
//   of the clip's source range covers the plate's frame (convex quad containment, capped at 10x),
//   one factor on every frame so the zoom never pops.
// - Hold: a frame without a valid surface sample takes the nearest stabilized frame of its tracked
//   interval; without Hold (or without any) only the Auto Scale zoom applies there.
// The per-frame corner series, its smoothing sums and the Auto Scale factor are a bounded
// process-wide memo (16 entries, 32 MiB) keyed by the owner identities of the frame table, the
// surface's samples and its Enabled keys, its keys and the plate size. The warp is computed in
// raw source pixels: with a known lens the interior of the plate is approximated by a plain
// homography (the corners stay exact).
#include "vecto/core/document_value_types.hpp"

#include <array>
#include <cstdint>
#include <string>

namespace vecto::core {
class TrackConstraintLookup;

struct PerspectiveStabilizeSettings final {
  bool hold{true}, smooth{}, auto_scale{};
  std::int64_t smoothing{15};  // the Smooth window's radius in source frames (0..kStabilizeSmoothingMax)
  double reference_frame{};    // a source frame number (the Tracks list's numbering)
};
struct PerspectiveStabilization final {
  std::array<Point, 4> corners{};  // footage local: where the plate's corners (TL, TR, BR, BL) go
  bool valid{};                    // the warp applies (false: the incoming pin values hold)
  bool held{};
  double auto_scale{1};
  std::string problem;  // structural or setup: fails the node
  std::string note;     // ordinary: lost, not tracked here, Auto Scale limited
};

// The stabilization of `surface` (a surface track of `tracker`) on the lookup's frame.
[[nodiscard]] PerspectiveStabilization perspective_stabilization(TrackConstraintLookup&, const Uuid& tracker, const Uuid& surface,
                                                                  const PerspectiveStabilizeSettings&);
// Diagnostics: corner series built by this process.
[[nodiscard]] std::uint64_t perspective_stabilize_series_builds() noexcept;
}  // namespace vecto::core
