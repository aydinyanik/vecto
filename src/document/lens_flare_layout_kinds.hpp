#pragma once

#include "vecto/core/evaluated_lens_flare.hpp"

namespace vecto::core {
// One Ghost Chain's ghosts on the light-centre axis (lens_flare_layout.cpp); Iris uses
// it for its single ghost.
void add_lens_flare_ghosts(EvaluatedLensFlare&, const LensFlareElement&, const LensFlareLightValues&,
                           double chain_energy);
// The LF-2a kinds (Ring .. Caustic) of one enabled element with its base `energy`
// (Strength x Intensity x Amount); Lens Center, light and frame come from `flare`.
void add_lens_flare_lf2_element(EvaluatedLensFlare&, const LensFlareElement&, const LensFlareLightValues&,
                                double energy);
// The light's distance from the Lens Center in half-diagonals of the frame: 0 at the
// centre, 1 at a corner, exactly 0.5 half-way (at most 1.5 past the frame).
[[nodiscard]] double lens_flare_off_axis(const EvaluatedLensFlare&) noexcept;
// Off-Axis Chromatic / Length: 1 + growth (2 rho - 1), never negative.
[[nodiscard]] double lens_flare_off_axis_factor(const EvaluatedLensFlare&, double growth) noexcept;
// The light's offset from its neutral position, in half-diagonals: zero exactly with the
// light at the FX's default Position relative to the Lens Center of the 1920x1080
// frame the starter looks are tuned for (Motion Twinkle and Ray Motion are static there).
[[nodiscard]] Point lens_flare_motion_offset(const EvaluatedLensFlare&) noexcept;
// Lens Sweep on a ghost or texture at axis position d, `distance` from the Lens Center and
// `off_axis` half-diagonals out: squashed on the light's side, swept around the centre beyond it.
void lens_flare_apply_lens_sweep(LensFlareInstance&, double amount, double d, double distance, double off_axis) noexcept;
// P = C + d (S - C): the axis point at signed position d (1 at the light, 0 at the
// Lens Center, negative across it).
[[nodiscard]] Point lens_flare_on_axis(const EvaluatedLensFlare&, double d) noexcept;
// Whether a shape of `reach` around `center` can light any of the frame.
[[nodiscard]] bool lens_flare_reaches_frame(const EvaluatedLensFlare&, Point center, double reach) noexcept;
// The colour of a ramp at t (0..1; white when empty).
[[nodiscard]] Color lens_flare_ramp_color(std::vector<GradientStop> stops, double t);

// LF-7 (lens_flare_layout_features.cpp). The new kinds: Lens Orbs as ghost instances,
// a Chroma Fan as one fan instance.
void add_lens_flare_orbs(EvaluatedLensFlare&, const LensFlareElement&, const LensFlareLightValues&, double energy);
void add_lens_flare_fan(EvaluatedLensFlare&, const LensFlareElement&, const LensFlareLightValues&, double energy);
// The element's LF-7 values on the instances [first, end) it produced: the ray block,
// streak, hoop, glow and ghost values, and a ghost's Texture as a masked texture
// instance after it. Neutral values leave the instances exactly as they were.
void apply_lens_flare_element_features(EvaluatedLensFlare&, std::size_t first, const LensFlareElement&,
                                       const LensFlareLightValues&);
} // namespace vecto::core
