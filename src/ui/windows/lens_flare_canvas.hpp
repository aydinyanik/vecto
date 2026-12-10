#pragma once
#include "transform_handle_widget.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/evaluated_lens_flare.hpp"
#include <array>
#include <optional>
#include <utility>
#include <vector>

namespace vecto::ui::windows {
// The Lens Flare canvas guide in canvas world units (the flare's artboard units through
// EvaluatedLensFlare::artboard_to_world): the Light handle,
// the outer ring handle (its radius shows Size), the Lens Center handle, the
// dashed light-centre axis across the frame and one marker per ghost. A population or
// Bright Spots flare shows the axis and markers of one guide light only.
struct LensFlareCanvasLayout final {
  core::Point light{}, ring{}, center{};
  double ring_radius{};
  std::array<core::Point, 2> axis{};
  std::vector<std::pair<core::Uuid, core::Point>> markers;
};
// A detected Bright Spot from the asynchronous report (active spots only).
struct LensFlareGuideSpot final {
  core::Point position{};
  float weight{};
};
// The light the guide follows: `light` indexes EvaluatedLensFlare::lights, `position` is
// where it is now (a Bright Spot moves away from its cell's centre on the GPU).
struct LensFlareGuideLight final {
  std::size_t light{};
  core::Point position{};
};
// The selected light when it still exists, otherwise the brightest. Nullopt for a single
// light and for Bright Spots with nothing detected yet.
[[nodiscard]] std::optional<LensFlareGuideLight> lens_flare_guide_light(const core::EvaluatedLensFlare&,
    const core::LensFlareSettings&, std::optional<std::uint64_t> selected, const std::vector<LensFlareGuideSpot>& spots);
[[nodiscard]] double lens_flare_ring_radius(const core::LensFlareSettings&) noexcept;
[[nodiscard]] LensFlareCanvasLayout lens_flare_canvas_layout(const core::EvaluatedLensFlare&, const core::LensFlareSettings&,
    std::optional<std::uint64_t> selected = {}, const std::vector<LensFlareGuideSpot>& spots = {});
// The identity of the light whose disc is under the canvas point `world`, the nearest when discs overlap;
// `tolerance` is the smallest disc radius to hit, in artboard units.
[[nodiscard]] std::optional<std::uint64_t> lens_flare_light_at(const core::EvaluatedLensFlare&, const core::LensFlareSettings&,
    const std::vector<LensFlareGuideSpot>& spots, core::Point world, double tolerance);
// The active spots of the newest report for this FX and flare (empty unless Bright Spots).
[[nodiscard]] std::vector<LensFlareGuideSpot> lens_flare_guide_spots(const core::Uuid& effect, const core::EvaluatedLensFlare&);
// The edit a handle drag makes from its drag-start values (artboard units): the
// Light moves Position (Point mode) or Offset (Object and Bright Spots modes; in
// Bright Spots the handle sits at the frame centre plus Offset); Alt-dragging the
// Light, or dragging the Lens Center, moves the Lens Center; the ring scales Size
// (Shift: Intensity) by the pointer's distance ratio from the light. Nullopt when
// nothing changes.
[[nodiscard]] std::optional<core::EffectProperties> lens_flare_handle_patch(TransformHandle, const core::EffectEntry& start,
    core::Point light, core::Point start_world, core::Point sample_world, bool shift, bool alt);
// The ghost marker under the canvas point `world` within `tolerance` canvas units, if any.
[[nodiscard]] std::optional<core::Uuid> lens_flare_marker_at(const LensFlareCanvasLayout&, core::Point world, double tolerance);
} // namespace vecto::ui::windows
