#pragma once
// The perspective-stabilized plate (TRACK-002; docs/features/motion-tracking.md 7): every conversion
// of track samples through a footage's evaluated placement goes through this map.
//
// A Perspective Stabilize graph drives a Corner Pin on its footage (surface_stabilize.hpp), so the
// footage's evaluated placement is its world transform after the pin's warp of the plate: W, the
// homography of the plate rectangle onto the pin's evaluated quad (its graph-written corners, mode
// and Strength on this frame). Track followers, Track and Surface Samples (Surface Pin inserts,
// Follow Surface Envelopes, Track links), the tracker overlay and its handles convert a footage-local
// sample point p to world as world(W(p)), and an analysis mask drawn over the stabilized view maps
// back through W⁻¹ into source pixels. The Surface Stabilize node itself reads the raw samples (it
// never converts through W), so the stabilizing pin cannot feed back into its own input; Footage
// Local and Source Pixels samples stay raw (the plate's own coordinates), as with the 2-D Stabilize.
//
// Only Corner Pins a Perspective Stabilize graph drives count (other effects of the footage are not
// part of its placement). Unsupported, with a problem: a stabilizing pin that is not the footage's
// first enabled effect (an effect before it changes the pin's incoming rectangle, which the
// conversion cannot know before rendering; Stabilize inserts its pin first), a pin whose Strength has
// Field layers, a pin in an FX group, or a pin with a lens.
#include "vecto/core/animation.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/projective_transform.hpp"

#include <array>
#include <optional>
#include <span>
#include <string>

namespace vecto::core {
class Document;

struct TrackingPlateWarp final {
  std::optional<ProjectiveTransform> warp;  // raw footage local -> displayed footage local; none: identity
  std::optional<ProjectiveTransform> inverse;
  std::string problem;                       // conversions through this footage are unsupported (structural)
  // Displayed (stabilized) position of a raw footage-local point; none beyond the warp's horizon.
  [[nodiscard]] std::optional<Point> to_displayed(Point raw) const noexcept {
    if (!warp) return raw;
    return warp->in_front(raw) ? warp->map(raw) : std::nullopt;
  }
  [[nodiscard]] std::optional<Point> to_raw(Point displayed) const noexcept {
    if (!warp || !inverse) return displayed;
    const auto raw = inverse->map(displayed);
    return raw && warp->in_front(*raw) ? raw : std::nullopt;
  }
  // The warp's linear part at raw point `raw` (a, b, c, d of an affine with zero translation; the
  // identity without a warp), so orientation-carrying consumers turn and scale with the plate.
  [[nodiscard]] std::optional<std::array<double, 4>> jacobian(Point raw) const noexcept {
    if (!warp) return std::array<double, 4>{1, 0, 0, 1};
    const auto ex = warp->differential(raw, {1, 0}), ey = warp->differential(raw, {0, 1});
    if (!ex || !ey) return std::nullopt;
    return std::array<double, 4>{ex->x, ex->y, ey->x, ey->y};
  }
};

// The plate warp of `footage` in `evaluated` (a document with this frame's graph writes applied);
// identity when no Perspective Stabilize pin applies. `writes`: the frame's graph writes, for the
// published frame document (it keeps the authored values; the pin's corners are graph-written).
[[nodiscard]] TrackingPlateWarp tracking_plate_warp(const Document& evaluated, const Uuid& footage,
                                                    std::span<const AnimationSample> writes = {});
}  // namespace vecto::core
