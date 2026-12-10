#pragma once
// The 2.5D outlines of shadow catchers and area lights, so they can be placed with the
// path tracer off.
#include "vecto/core/spatial.hpp"

#include <array>
#include <vector>

namespace vecto::core {
struct CatcherOutline final {
  Uuid owner;
  std::array<Point, 4> corners;  // Canvas (workspace) coordinates, in plane order.
  friend bool operator==(const CatcherOutline&, const CatcherOutline&) = default;
};
// A catcher takes part in tracing and outlines when it is visible and it and every
// ancestor are enabled (the evaluator's enabled-branch rule). Pass the sampled
// document so animated Visibility/Enabled apply.
[[nodiscard]] bool catcher_active(const Document&, const Uuid& owner) noexcept;
// Every active catcher (catcher_active) of `artboard` whose four corners
// project through `view`: plane-local (±w/2, ±h/2, 0) -> spatial_world(owner) ->
// project_spatial_view_point(view, lens included) -> the artboard's workspace transform. Catchers with a
// corner behind the camera are left out.
[[nodiscard]] std::vector<CatcherOutline> catcher_outlines(const Document&, const Uuid& artboard,
                                                           const CameraView& view);
// An area light's outline: its rectangle and an aim segment from its centre along its
// emission axis (local +Z), min(Width, Height) / 2 long.
struct LightOutline final {
  Uuid owner;
  std::array<Point, 4> corners;  // Canvas (workspace) coordinates, in rectangle order.
  std::array<Point, 2> aim;      // Centre, then the point along the emission axis.
  friend bool operator==(const LightOutline&, const LightOutline&) = default;
};
// Every active (catcher_active) area light of `artboard` projected like catcher_outlines;
// lights with a point behind the camera are left out.
[[nodiscard]] std::vector<LightOutline> area_light_outlines(const Document&, const Uuid& artboard,
                                                            const CameraView& view);
}  // namespace vecto::core
