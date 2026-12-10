#pragma once

#include "vecto/core/color.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/material.hpp"
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
// Lens Flare FX: an optical flare added over the owner's artboard. Positions and
// lengths are artboard units (the owning artboard's top-left origin); the FX
// output covers that whole artboard. The light is a Point or follows an Object's
// origin (plus Offset); the Lens Center is the artboard centre plus its offset.
// Elements are an ordered list with stable IDs: their animation tracks and Field
// targets are addressed by element ID, so reorder and duplicate never detach them.
// Bright Spots (LF-4b): the lights are the brightest spots of the FX's own input image,
// detected on the GPU every frame (see LensFlareSpotGrid).
enum class LensFlareSourceMode : std::uint8_t { point, object, bright_spots };
enum class LensFlareShow : std::uint8_t { image_and_flare, flare_only };
// LF-2a appends Ring .. Caustic, LF-5 Textured, LF-7 Lens Orbs and Chroma Fan; the order
// is the Add menu's and never changes.
enum class LensFlareElementKind : std::uint8_t {
  glow, streak, ghost_chain, lens_dirt, ring, hoop, multi_streak, iris, starburst, glint, sparkle, shimmer, caustic,
  textured, lens_orbs, chroma_fan, moon, image_ghost
};
inline constexpr std::size_t kLensFlareElementKinds = 18;
// Flicker: Smooth drifts, Twitchy jumps from step to step.
enum class LensFlareFlickerStyle : std::uint8_t { smooth, twitchy, pulse };
// The lens-surface dirt mask: the built-in procedural generator, a document image or
// (LF-5) one of the built-in lens-surface textures (Library).
enum class LensFlareDirtSource : std::uint8_t { generated, image, library };
// The built-in lens-surface textures of the Library dirt source (LF-5): original,
// generated procedurally by Vecto (lens_flare_textures.hpp). Grouped by what collects
// on the glass, so related textures sit together in the picker; documents store the
// name, not the position.
enum class LensFlareSurface : std::uint8_t {
  dusty, fine_dust, heavy_dust, fingerprinted, thumb_smudge, scratched, hairline_scratches, deep_gouges, smeared,
  wipe_streaks, fogged, breath_fog, swirl_cleaned, tight_swirls, pollen, pollen_clumps, lint_fibres, stray_hairs,
  oily_film, oil_slick, worn_coating, peeling_coating, lens_fungus, water_spots, frost_ferns, hoarfrost,
  cracked_ice, frozen_over
};
inline constexpr std::size_t kLensFlareSurfaces = 28;
// The Library source's variant and size on the frame. Never keyed: a new seed regenerates
// the texture, so like the FX Baker settings they stay out of the FX field table.
inline constexpr std::int32_t kLensFlareSurfaceSeedMin = 0, kLensFlareSurfaceSeedMax = 100000;
inline constexpr double kLensFlareSurfaceScaleMin = .25, kLensFlareSurfaceScaleMax = 4.;
// The built-in optical textures a Textured element draws (LF-5): original, generated
// procedurally by Vecto (lens_flare_textures.hpp). The element's Texture is the index.
// Shapes drawn at the light come first, then the internal reflections drawn on the axis
// (irises, bokeh). Rays, glints, sparkles and plain streaks are not textures: the
// Starburst, Glint, Sparkle, Multi-Streak and Streak elements draw them with live controls.
inline constexpr std::size_t kLensFlareOpticalTextures = 16;
inline constexpr std::array<std::string_view, kLensFlareOpticalTextures> lens_flare_optical_texture_names{
    "streak_fan", "light_leak_warm", "light_leak_prism", "rainbow_halo", "iris_5", "iris_6", "iris_7_curved", "iris_8",
    "iris_9_curved", "bokeh_onion", "bokeh_soap_bubble", "bokeh_cats_eye", "bokeh_dusty", "bokeh_mirror_ring",
    "caustic_fan", "chromatic_orb"};
inline constexpr std::array<std::string_view, kLensFlareOpticalTextures> lens_flare_optical_texture_labels{
    "Streak Fan", "Warm Light Leak", "Prism Leak", "Rainbow Halo", "Iris 5 Blades", "Iris 6 Blades", "Iris 7 Curved",
    "Iris 8 Blades", "Iris 9 Curved", "Onion Bokeh", "Soap Bubble Bokeh", "Cat's Eye Bokeh", "Dusty Bokeh",
    "Mirror Ring Bokeh", "Caustic Fan", "Chromatic Orb"};
// Quality with many lights (LF-4a): Exact renders every light fully; Fast renders the
// kLensFlareFastFullLights brightest lights fully and every other light as its disc
// and Glow elements only, so the cost stays near constant as a population grows.
enum class LensFlareQuality : std::uint8_t { exact, fast };
inline constexpr std::size_t kLensFlareFastFullLights = 8;
inline constexpr std::array<std::string_view, 3> lens_flare_source_mode_names{"point", "object", "bright_spots"};
inline constexpr std::array<std::string_view, 3> lens_flare_source_mode_labels{"Point", "Object", "Bright Spots"};
inline constexpr std::array<std::string_view, 2> lens_flare_show_names{"image_and_flare", "flare_only"};
inline constexpr std::array<std::string_view, 2> lens_flare_show_labels{"Image + Flare", "Flare Only"};
inline constexpr std::array<std::string_view, kLensFlareElementKinds> lens_flare_element_kind_names{
    "glow", "streak", "ghost_chain", "lens_dirt", "ring", "hoop", "multi_streak", "iris", "starburst", "glint",
    "sparkle", "shimmer", "caustic", "textured", "lens_orbs", "chroma_fan", "moon", "image_ghost"};
inline constexpr std::array<std::string_view, kLensFlareElementKinds> lens_flare_element_kind_labels{
    "Glow", "Streak", "Ghost Chain", "Lens Dirt", "Ring", "Hoop", "Multi-Streak", "Iris", "Starburst", "Glint",
    "Sparkle", "Shimmer", "Caustic", "Textured", "Lens Orbs", "Chroma Fan", "Moon", "Image Ghost"};
inline constexpr std::array<std::string_view, 3> lens_flare_flicker_style_names{"smooth", "twitchy", "pulse"};
inline constexpr std::array<std::string_view, 3> lens_flare_flicker_style_labels{"Smooth", "Twitchy", "Pulse"};
inline constexpr std::array<std::string_view, 3> lens_flare_dirt_source_names{"generated", "image", "library"};
inline constexpr std::array<std::string_view, 3> lens_flare_dirt_source_labels{"Generated", "Image", "Library"};
inline constexpr std::array<std::string_view, kLensFlareSurfaces> lens_flare_surface_names{
    "dusty", "fine_dust", "heavy_dust", "fingerprinted", "thumb_smudge", "scratched", "hairline_scratches",
    "deep_gouges", "smeared", "wipe_streaks", "fogged", "breath_fog", "swirl_cleaned", "tight_swirls", "pollen",
    "pollen_clumps", "lint_fibres", "stray_hairs", "oily_film", "oil_slick", "worn_coating", "peeling_coating",
    "lens_fungus", "water_spots", "frost_ferns", "hoarfrost", "cracked_ice", "frozen_over"};
inline constexpr std::array<std::string_view, kLensFlareSurfaces> lens_flare_surface_labels{
    "Dusty", "Fine Dust", "Heavy Dust", "Fingerprinted", "Thumb Smudge", "Scratched", "Hairline Scratches",
    "Deep Gouges", "Smeared", "Wipe Streaks", "Fogged", "Breath Fog", "Cleaned With Swirls", "Tight Swirls", "Pollen",
    "Pollen Clumps", "Lint and Fibres", "Stray Hairs", "Oily Film", "Oil Slick", "Worn Coating", "Peeling Coating",
    "Lens Fungus", "Water Spots", "Frost Ferns", "Hoarfrost", "Cracked Ice", "Frozen Over"};
inline constexpr std::array<std::string_view, 2> lens_flare_quality_names{"exact", "fast"};
inline constexpr std::array<std::string_view, 2> lens_flare_quality_labels{"Exact", "Fast"};
[[nodiscard]] std::string_view lens_flare_enum_name(LensFlareSourceMode) noexcept;
[[nodiscard]] std::string_view lens_flare_enum_name(LensFlareShow) noexcept;
[[nodiscard]] std::string_view lens_flare_enum_name(LensFlareElementKind) noexcept;
[[nodiscard]] std::string_view lens_flare_enum_name(LensFlareDirtSource) noexcept;
[[nodiscard]] std::string_view lens_flare_enum_name(LensFlareFlickerStyle) noexcept;
[[nodiscard]] std::string_view lens_flare_enum_name(LensFlareQuality) noexcept;
[[nodiscard]] std::string_view lens_flare_enum_name(LensFlareSurface) noexcept;
template <class T> [[nodiscard]] std::optional<T> parse_lens_flare_enum(std::string_view) noexcept;
template <> std::optional<LensFlareSourceMode> parse_lens_flare_enum(std::string_view) noexcept;
template <> std::optional<LensFlareShow> parse_lens_flare_enum(std::string_view) noexcept;
template <> std::optional<LensFlareElementKind> parse_lens_flare_enum(std::string_view) noexcept;
template <> std::optional<LensFlareDirtSource> parse_lens_flare_enum(std::string_view) noexcept;
template <> std::optional<LensFlareFlickerStyle> parse_lens_flare_enum(std::string_view) noexcept;
template <> std::optional<LensFlareQuality> parse_lens_flare_enum(std::string_view) noexcept;
template <> std::optional<LensFlareSurface> parse_lens_flare_enum(std::string_view) noexcept;

// Light and Look properties. None is a Field target: Fields only occlude the
// light (lens_flare_occlusion_target).
// MEMBER, DEFAULT, MINIMUM, MAXIMUM, LABEL, DISPLAY SCALE, SUFFIX
#define VECTO_LENS_FLARE_PROPERTIES(V) \
  V(strength, 1., 0., 10., "Strength", 100., " %") \
  V(position_x, 480., -100000., 100000., "Position X", 1., " px") \
  V(position_y, 270., -100000., 100000., "Position Y", 1., " px") \
  V(offset_x, 0., -100000., 100000., "Offset X", 1., " px") \
  V(offset_y, 0., -100000., 100000., "Offset Y", 1., " px") \
  V(source_size, 10., 0., 10000., "Source Size", 1., " px") \
  V(center_offset_x, 0., -100000., 100000., "Center Offset X", 1., " px") \
  V(center_offset_y, 0., -100000., 100000., "Center Offset Y", 1., " px") \
  V(intensity, 1., 0., 10., "Intensity", 100., " %") \
  V(size, 1., 0., 10., "Size", 100., " %") \
  V(anamorphic, 0., 0., 1., "Anamorphic", 100., " %") \
  V(ghosts, 1., 0., 10., "Ghosts", 100., " %") \
  V(chromatic, 1., 0., 10., "Chromatic", 100., " %") \
  V(dirt_dust, .6, 0., 1., "Dust", 100., " %") \
  V(dirt_smudges, .35, 0., 1., "Smudges", 100., " %") \
  V(dirt_fingerprints, .15, 0., 1., "Fingerprints", 100., " %") \
  V(dirt_scratches, .4, 0., 1., "Scratches", 100., " %") \
  V(dirt_seed, 1., 0., 100000., "Dirt Seed", 1., "") \
  V(dirt_density, .5, 0., 1., "Dirt Density", 100., " %") \
  V(dirt_scale, 1., .1, 10., "Dirt Scale", 100., " %") \
  V(flicker, 0., 0., 1., "Flicker", 100., " %") \
  V(flicker_speed, 6., 0., 60., "Flicker Speed", 1., " Hz") \
  V(flicker_seed, 1., 0., 100000., "Flicker Seed", 1., "") \
  V(fog_evolution, .12, 0., 10., "Fog Evolution", 100., " %") \
  V(aperture_blades, 6., 0., 16., "Blades", 1., "") \
  V(aperture_roundness, .25, 0., 1., "Roundness", 100., " %") \
  V(aperture_rotation, 0., -3600., 3600., "Rotation", 1., "\xC2\xB0") \
  V(max_lights, 100., 1., 1000., "Max Lights", 1., "") \
  V(center_falloff, 0., 0., 1., "Center Falloff", 100., " %") \
  V(vary_intensity, .2, 0., 1., "Vary Intensity", 100., " %") \
  V(vary_rotation, .3, 0., 1., "Vary Rotation", 100., " %") \
  V(vary_spacing, .1, 0., 1., "Vary Spacing", 100., " %") \
  V(variation_seed, 1., 0., 100000., "Variation Seed", 1., "") \
  V(spot_threshold, .8, 0., 16., "Threshold", 100., " %") \
  V(spot_spacing, 120., 1., 100000., "Min Spacing", 1., " px") \
  V(spot_size_by_area, .5, 0., 1., "Size by Area", 100., " %") \
  V(spot_stability, .5, 0., 1., "Stability", 100., " %") \
  V(spot_color_from_image, 1., 0., 1., "Color From Image", 100., " %") \
  V(spot_intensity_from_brightness, 1., 0., 1., "Intensity from Brightness", 100., " %") \
  V(lens_dirt, 1., 0., 10., "Lens Dirt", 100., " %")

// The lens-surface mask (dirt_*) is one greyscale mask per flare, pinned to the
// artboard frame (the lens), not the scene. Dirt Seed is a whole number. The Lens Dirt
// Look macro (LF-5) scales every Lens Dirt element's brightness and every Dirt
// Influence (the latter capped at 100 %).
// Flicker (LF-2a) dims the whole flare over absolute artboard time (seeded by the
// whole-number Flicker Seed), so a direct seek equals playback; 0 is steady.
// Aperture (LF-2a): the lens's shared Blades (whole number; 0 round, 3..16 blades),
// Roundness and Rotation that Ghost Chain, Iris and Starburst elements inherit when
// their Use Lens Aperture is on.
//
// Population lights (LF-4a): in Object mode a Light Object that publishes members (a
// Cloner, a particle emitter, a Group, a Blend) gives one light per member at the
// member's position plus Offset, at most Max Lights (whole number; the brightest,
// ties in member order). Center Falloff dims lights away from the Lens Center (100 %:
// dark at a frame corner). Vary Intensity / Rotation / Spacing jitter each light's
// brightness, the rotation of its starbursts and aperture shapes, and its ghost
// spacing along the axis, seeded by the member's identity and the whole-number
// Variation Seed, so culling or reordering members never reseeds a light. A single
// light (Point mode, a plain Light Object) ignores every one of these values.
//
// Bright Spots (LF-4b): Threshold is the linear luminance a spot's brightest pixel must
// reach (100 % = white); Min Spacing (artboard units) keeps lights apart and sets the
// analysis cell size; Size by Area scales each light's Size by its spot's area; Stability
// widens the soft edges (threshold knee, cell hand-over, spacing and Max Lights
// cross-fades) that keep moving or flickering spots from popping, without reading any
// other frame; Color From Image mixes Light Color towards the spot's own colour;
// Intensity from Brightness scales each light by how far its spot rises above
// Threshold. Max Lights, Center Falloff, the Vary values, Offset and Quality act as for
// a population; the identity of a light is its analysis cell.

// Element attributes. KIND is the family the attribute acts on (all: every
// family; dirt_kinds: the kinds that read the Lens Surface mask). None is a Field target.
// Occlusion Response is the exponent of the light's visibility V (0..1) over the
// source disc that scales the element's brightness: V^response. 0 ignores
// occlusion; its default depends on the kind (lens_flare_element_default).
// MEMBER, DEFAULT, MINIMUM, MAXIMUM, LABEL, DISPLAY SCALE, SUFFIX, KIND
#define VECTO_LENS_FLARE_ELEMENT_PROPERTIES(V) \
  V(amount, 1., 0., 10., "Amount", 100., " %", all) \
  V(core_radius, 16., 0., 10000., "Core Radius", 1., " px", core_kinds) \
  V(halo_radius, 240., 0., 20000., "Halo Radius", 1., " px", glow) \
  V(dirt_influence, 0., 0., 1., "Dirt Influence", 100., " %", dirt_kinds) \
  V(halo, .35, 0., 10., "Halo", 100., " %", glow) \
  V(falloff, 2., .1, 10., "Falloff", 1., "", glow) \
  V(length, 900., 0., 100000., "Length", 1., " px", lengths) \
  V(thickness, 3., 0., 1000., "Thickness", 1., " px", line_kinds) \
  V(taper, .7, 0., 1., "Taper", 100., " %", tapered) \
  V(angle, 0., -3600., 3600., "Angle", 1., "\xC2\xB0", angled) \
  V(stretch, 1., 0., 10., "Anamorphic Stretch", 100., " %", streak_kinds) \
  V(axis_from, .5, -4., 4., "Axis From", 100., " %", chain_kinds) \
  V(axis_to, -1.2, -4., 4., "Axis To", 100., " %", chain_kinds) \
  V(size_from, 36., 0., 10000., "Size From", 1., " px", ghost_chain_or_orbs) \
  V(size_to, 140., 0., 10000., "Size To", 1., " px", ghost_chain_or_orbs) \
  V(roundness, .25, 0., 1., "Roundness", 100., " %", aperture_kinds) \
  V(rotation, 0., -3600., 3600., "Rotation", 1., "\xC2\xB0", rotated) \
  V(edge, .35, 0., 1., "Edge", 100., " %", edged) \
  V(fill, .3, 0., 1., "Fill", 100., " %", filled) \
  V(softness, .35, 0., 1., "Softness", 100., " %", soft_kinds) \
  V(chromatic_spread, .12, 0., 1., "Chromatic Spread", 100., " %", chromatic_or_dirt) \
  V(clip, .5, 0., 1., "Clip", 100., " %", ghost_kinds) \
  V(clip_softness, .5, 0., 1., "Clip Softness", 100., " %", ghost_kinds) \
  V(side_falloff, .5, 0., 1., "Side Falloff", 100., " %", ghost_kinds) \
  V(lens_sweep, 0., 0., 1., "Lens Sweep", 100., " %", sweep_kinds) \
  V(coating_shift, .3, 0., 1., "Coating Shift", 100., " %", chain_kinds) \
  V(size_dims, .6, 0., 1., "Size Dims Brightness", 100., " %", chain_kinds) \
  V(edge_wobble, .2, 0., 1., "Edge Wobble", 100., " %", rimmed) \
  V(variation, .5, 0., 1., "Variation", 100., " %", varied) \
  V(reveal, 1., 0., 10., "Reveal", 100., " %", lens_dirt) \
  V(contrast, .3, 0., 1., "Contrast", 100., " %", lens_dirt) \
  V(spread, .5, 0., 1., "Spread", 100., " %", lens_dirt) \
  V(veil, .25, 0., 1., "Veil", 100., " %", dirt_or_image_ghost) \
  V(highlights, 1., 0., 10., "Highlights", 100., " %", lens_dirt) \
  V(sharpness, .6, 0., 1., "Sharpness", 100., " %", lens_dirt) \
  V(reach, .5, 0., 1., "Reach", 100., " %", dirt_or_orbs) \
  V(drift, 0., 0., 1000., "Drift", 1., " px/s", orbs_only) \
  V(occlusion_response, 1., 0., 8., "Occlusion Response", 1., "", all) \
  V(axis, -.5, -4., 4., "Axis Position", 100., " %", on_axis) \
  V(radius, 200., 0., 20000., "Radius", 1., " px", radial) \
  V(ring_width, 12., 0., 2000., "Width", 1., " px", rings) \
  V(arc_start, -40., -360., 360., "Arc Start", 1., "\xC2\xB0", hoop) \
  V(arc_end, 40., -360., 360., "Arc End", 1., "\xC2\xB0", hoop) \
  V(depth, .35, 0., 1., "Depth", 100., " %", caustic) \
  V(speed, 1.5, 0., 60., "Speed", 1., " Hz", animated_kinds) \
  V(shimmer, 0., 0., 1., "Shimmer", 100., " %", all) \
  V(shimmer_speed, 2., 0., 60., "Shimmer Speed", 1., " Hz", all) \
  V(chromatic_growth, 0., 0., 1., "Off-Axis Chromatic", 100., " %", chromatic_kinds) \
  V(length_growth, 0., 0., 1., "Off-Axis Length", 100., " %", streak_kinds) \
  V(ring_side_falloff, 0., 0., 1., "Side Falloff", 100., " %", rings) \
  V(motion_twinkle, 0., 0., 1., "Motion Twinkle", 100., " %", sparkle) \
  V(ray_motion, 0., 0., 1., "Ray Motion", 100., " %", rayed) \
  V(aspect, 1., .05, 20., "Aspect", 100., " %", aspect_kinds) \
  V(inner_radius, 0., 0., 20000., "Inner Radius", 1., " px", inner_kinds) \
  V(inner_softness, 60., 0., 20000., "Inner Softness", 1., " px", inner_kinds) \
  V(rainbow, 0., -1., 1., "Rainbow", 100., " %", inner_kinds) \
  V(cone_direction, 0., -3600., 3600., "Cone Direction", 1., "\xC2\xB0", coned) \
  V(cone_spread, 360., 0., 360., "Cone Spread", 1., "\xC2\xB0", coned) \
  V(cone_softness, 20., 0., 180., "Cone Softness", 1., "\xC2\xB0", coned) \
  V(cone_focus, 0., 0., 1., "Spread by Distance", 100., " %", coned) \
  V(ray_softness, 0., 0., 1., "Ray Softness", 100., " %", line_kinds) \
  V(thickness_jitter, 1., 0., 2., "Thickness Jitter", 100., " %", jittered) \
  V(complexity, 0., 0., 1., "Complexity", 100., " %", rayed) \
  V(evolution, 0., -100000., 100000., "Evolution", 1., "\xC2\xB0", rayed) \
  V(offset, 0., -100000., 100000., "Offset", 1., " px", streak_kinds) \
  V(follow, 1., -2., 2., "Follow", 100., " %", streak_kinds) \
  V(asymmetry, 0., -1., 1., "Asymmetry", 100., " %", streak_kinds) \
  V(chromatic_split, 0., 0., 1000., "Chromatic Split", 1., " px", streak_kinds) \
  V(glow_width, 3., 0., 50., "Glow Width", 100., " %", streak_kinds) \
  V(break_up, 0., 0., 1., "Break Up", 100., " %", streak_kinds) \
  V(fog, 0., 0., 1., "Fog", 100., " %", fan_kinds) \
  V(fog_scale, 420., 10., 20000., "Fog Scale", 1., " px", fan_kinds) \
  V(fog_drift, 0., -5000., 5000., "Fog Drift", 1., " px", fan_kinds) \
  V(break_size, 180., 1., 20000., "Piece Size", 1., " px", streak_kinds) \
  V(break_spread, 0., 0., 2000., "Piece Spread", 1., " px", streak_kinds) \
  V(break_growth, 0., 0., 1., "Opens with Size", 100., " %", streak_kinds) \
  V(break_slide, 0., 0., 1., "Stick to Lens", 100., " %", streak_kinds) \
  V(break_edge, .5, 0., 1., "Piece Edge", 100., " %", streak_kinds) \
  V(streaks, 0., 0., 1., "Streaks", 100., " %", rings) \
  V(streak_length, 80., 0., 20000., "Streak Length", 1., " px", rings) \
  V(streak_thickness, 1., .2, 3., "Streak Thickness", 100., " %", rings) \
  V(streak_rainbow, 0., -1., 1., "Streak Rainbow", 100., " %", rings) \
  V(streak_motion, 0., 0., 1., "Streak Motion", 100., " %", rings) \
  V(moon_phase, .73, 0., 1., "Phase", 100., " %", moon) \
  V(ghost_threshold, .6, 0., 16., "Threshold", 100., " %", image_ghost) \
  V(ghost_knee, .35, 0., 1., "Threshold Softness", 100., " %", image_ghost) \
  V(highlight_recovery, 2., 0., 64., "Highlight Recovery", 100., " %", image_ghost) \
  V(source_color, 1., 0., 1., "Source Color", 100., " %", image_ghost) \
  V(ghost_blur, 16., 0., 4000., "Blur", 1., " px", image_ghost) \
  V(curvature, .3, -1., 1., "Glass Curvature", 100., " %", image_ghost) \
  V(bounce_scale, -.86, -2., 2., "Bounce Scale", 100., " %", image_ghost) \
  V(bounce_energy, .6, 0., 1., "Bounce Brightness", 100., " %", image_ghost) \
  V(flare_lights, 0., 0., 16., "Flare Lights", 100., " %", image_ghost) \
  V(arc_softness, .6, 0., 1., "Arc Softness", 100., " %", hoop) \
  V(fill_gradient, .45, -1., 1., "Fill Gradient", 100., " %", orb_ghosts)

// Image Ghost: the frame's own highlights reflected inside the lens, read from the FX's
// input rather than drawn around a light, so its ghosts carry the shapes and colours of
// what is bright. It is one element of the flare however many lights there are. Axis
// From / To are each ghost's magnification through the Lens Center (negative: inverted).
// - Threshold / Threshold Softness: the linear level above which a pixel sends light into
//   the lens, with a soft edge so highlights fade in rather than pop.
// - Highlight Recovery: how much brighter than display white a clipped pixel really was.
// - Source Color: 100 % filters the source's colour through the coating (a red lamp behind
//   a green coating nearly vanishes), 0 % keeps only its brightness and the coating's tint.
// - Blur: the ghost's aperture radius in artboard units before Size. Each pixel of a
//   highlight spreads over the aperture shape, clipped by the lens rim towards the frame's
//   edge (Clip, Clip Softness), so small lamps become aperture shapes and large windows
//   stay recognisable.
// - Glass Curvature: how much the reflecting glass bends straight lines near the rim.
// - Bounces: how many times each ghost reflects again. Each bounce multiplies the
//   magnification by Bounce Scale and the brightness by Bounce Brightness, and widens the
//   Blur; Variation tilts and decenters each reflection, and more with every bounce.
// - Veil: the light scattered through the whole lens, lifting the shadows around highlights.
// - Flare Lights: adds the flare's own lights to the highlights, so a virtual light casts
//   image ghosts too. A Bright Spots flare's lights are already in the image.
// - Occlusion Response above 0: the FX's Mask-object occluders hide the highlights they cover.
//
// LF-2a kinds: Ring, Hoop and Caustic sit on the light-centre axis at Axis
// Position (like a ghost); Iris is one ghost there; Starburst, Glint, Sparkle and
// Shimmer sit at the light. Shimmer / Shimmer Speed (every kind) flicker the element
// over absolute artboard time; 0 is steady.
//
// Light-motion behaviours (LF-2c); each is 0 (no effect) unless a look opts in. They
// follow the light's position relative to the Lens Center, so a still light gives a
// still flare and a direct seek equals playback:
// - Off-Axis Chromatic / Off-Axis Length scale the chromatic spread (Ring, Hoop,
//   Ghost Chain, Iris, Caustic) or the streak length (Streak, Multi-Streak) by
//   1 + g (2 rho - 1), rho the light's distance from the Lens Center (0 there, 1 at a
//   frame corner): unchanged with the light half-way to a corner, less at the centre,
//   more towards the edge.
// - Side Falloff (Ring, Hoop) fades the side away from the light (a ring centred on
//   the light fades its side away from the Lens Center); like the Off-Axis values it
//   pivots half-way to a corner: none nearer the centre, full at the corner.
// - Motion Twinkle (Sparkle): each sparkle twinkles out and back in somewhere else,
//   and drifts while it shows, as the light moves.
// - Ray Motion (Starburst, Shimmer): each fine ray's length and brightness change on
//   their own as the light moves; the diffraction spikes stay locked to the aperture.
// Motion Twinkle and Ray Motion are neutral (the static pattern) with the light at the
// FX's default Position on the 1920x1080 frame the starter looks are tuned for.
//
// Lens Dirt: the lens-surface mask glows where light falling on the lens meets it.
// Reveal is the gain from that light to visibility (the shapes never change, only
// their brightness), Contrast keeps only the densest dirt. Highlights are the glints of
// line-like dirt (scratches, wipe marks, fingerprint ridges): a groove scatters light
// sideways, so a mark glints where it runs across the line to the light and the lit
// marks form arcs around it that slide along as the light moves. Sharpness narrows
// that angle; Reach is how far from the light marks still catch it. Spread is how far
// from the light the dirt still catches light (forward scattering; 0: only the
// flare's own radiance at the pixel; above 0 a light just outside the frame also
// lights the dirt). Veil is the veiling glare: a haze around the light, stronger on
// dirt, that softens the image under it. Chromatic Spread splits the Highlights like a
// grating: each colour glints at a slightly different angle, so the arcs fringe.
//
// Textured (LF-5) draws an image as a lens element: the built-in optical Texture (an
// index into lens_flare_optical_texture_names) or a document image (the element's
// `image`). It sits on the light-centre axis at Axis Position (1 at the light), Radius
// is half its height and Aspect its width over its height; Rotation turns it and Face
// Light adds the light's direction around the Lens Center, so it rotates as the light
// circles the frame. Color tints it, Chromatic Spread scales its red and blue apart.
// Texture -1 is None (a Textured element then draws only its document image).
//
// LF-7 element improvements. Every value's default is neutral (the earlier look):
// - Ray block (Streak, Multi-Streak, Starburst, Glint, Sparkle, Shimmer): Inner Radius
//   keeps the rays out of the core, fading them in over the Inner Softness before it
//   (artboard units before Size; the core stays). The colour ramp runs along each ray
//   (from the light to the tip) and Rainbow mixes in the spectrum along it (negative:
//   the other way round). Cone Direction / Spread / Softness keep only the rays inside
//   a cone around the light (360 deg: all of them); with Face Light the direction is
//   measured from the light's direction around the Lens Center. Ray Softness widens
//   the rays' cross-section with their energy kept. Variation is the rays' Length
//   Jitter; Thickness Jitter varies each ray's width (1 = the fine rays' earlier
//   spread; Multi-Streak and Sparkle start at 0).
// - Glow: Inner Radius / Inner Softness cut a dark hole (a ring-like glow), Aspect and
//   Angle stretch it into a turned ellipse, the ramp and Rainbow run over its radius.
// - Streak: Offset moves the whole element sideways from its Angle, off the core
//   (artboard units; a Multi-Streak's lines keep crossing at one point), Asymmetry makes
//   one side longer (positive: the side the Angle points to), Chromatic Split draws
//   red and blue copies that far across it, Glow Width is its soft glow's width as a
//   multiple of its Thickness.
// - Streak Follow: how far the line's height over the Lens Center tracks the light's,
//   measured across the line only. 100 % stays on the light, lower lags towards the Lens
//   Center and negative moves the opposite way, so lines with different values meet when
//   the light is level with the Lens Center and separate as it moves away. Size does not
//   change it, and Offset is added on top.
// - Streak break-up: Break Up cuts the line into separate pieces of uneven length,
//   brightness and thickness, staying whole next to the light (Seed picks the pattern).
//   A piece narrows to a point at its ends and stays bright, so it is lens-shaped rather
//   than a line that dims. Piece Edge goes from a soft cross-section to a flat, crisp one,
//   and only shows where the line has opened.
//   Piece Size is a piece's length before Size, so a larger flare spaces the pieces out
//   from the light. Piece Spread lets pieces leave the line sideways as the gaps open.
//   Opens with Size scales Break Up by the Size macro: at 100 %, Break Up is gone at
//   Size 50 %, as set at Size 100 % and doubled at Size 150 %. Stick to Lens holds the
//   pieces on the lens instead of on the light, so a moving light slides through them
//   and re-cuts them; animating Size never moves them sideways. Dirt Influence dims the
//   streak along its length by the Lens Surface mask.
// - Ring and Hoop streaks: Streaks replaces the perfect circle with fine radial streaks
//   of uneven width, length and brightness (Seed picks them; 0 % is the plain circle).
//   Streak Count is how many around the full circle, Streak Length their reach across
//   the ring before Size, Streak Thickness their width (higher closes the gaps between
//   them, with their energy kept), and Streak Rainbow the spectrum along each streak
//   (negative: the other way round). Streak Motion lets the streaks shift, lengthen and
//   fade smoothly as the light moves across the lens, each in its own direction, faster
//   when higher. It follows the light's position, not time: a still light keeps them
//   still, and a direct seek equals playback.
// - Moon: a generated cratered body, lit by a distant sun. Seed picks its surface and Phase
//   how much of the disc is lit (100 % full, 0 % new). Rotation turns the whole disc, and with
//   Face Light the lit side turns with the light's direction around the Lens Center. A Moon at
//   the light (Axis Position 100 %) is the light: it replaces the light's own disc.
// - Hoop: Arc Softness feathers the ends of its arc (Softness keeps the line's own).
// - Starburst / Shimmer: Complexity shortens alternate fine rays into long and short
//   tiers; Evolution (degrees, 360 = one full change) re-rolls the fine rays' lengths
//   smoothly as it is animated.
// - Ghost Chain, Iris, Lens Orbs: Fill Gradient shapes the body from the centre (-100 %:
//   bright centre) to the edge (100 %: bright rim); Texture draws a built-in optical
//   texture (or the element's document image) inside every ghost, at the Fill
//   brightness, instead of the plain fill. Fill 0 % already gives an outline only.
// - Lens Orbs: Count defocused aperture discs (the Aperture with Use Lens Aperture)
//   scattered from Seed over an ellipse of Radius and Aspect around Axis Position,
//   sized Size From..Size To and lit by the light: brightest near it, gone beyond
//   Reach (of the half frame diagonal). The Size macro scales the discs, not the area
//   they scatter over; a Count of 1 sits at the scatter's centre. Colour from Color
//   times the ramp across the orbs.
// - Chroma Fan: a spectral wedge from Axis Position (1 at the light) of Length, inside
//   the cone (Cone Direction / Spread / Softness, with Face Light), fading in over the
//   Inner Radius and out by Taper; Rainbow is the spectrum's strength across the wedge
//   (white at its point, dispersing outwards), its sign the order.
//
// INT MEMBER, DEFAULT, MINIMUM, MAXIMUM, LABEL, KIND. Blades 0 draws circles;
// 3..16 draws rounded polygons (a Starburst's diffraction spikes: one per blade for
// an even count, two for an odd one).
#define VECTO_LENS_FLARE_ELEMENT_INTEGERS(V) \
  V(count, 6, 1, 32, "Count", counted) \
  V(blades, 0, 0, 16, "Blades", aperture_kinds) \
  V(seed, 1, 0, 1000000, "Seed", seeded) \
  V(rays, 48, 3, 360, "Rays", rayed) \
  V(folds, 3, 1, 12, "Folds", caustic) \
  V(texture, -1, -1, std::int32_t(kLensFlareOpticalTextures) - 1, "Texture", textured_kinds) \
  V(streak_count, 360, 12, 2000, "Streak Count", rings) \
  V(bounces, 3, 1, 4, "Bounces", image_ghost)

inline constexpr std::size_t kLensFlareMaxElements = 32;
inline constexpr std::size_t kLensFlareMaxRampStops = 16;
inline constexpr std::size_t kLensFlareMaxNameLength = 64;

struct LensFlareElement final {
  Uuid id;
  LensFlareElementKind kind{LensFlareElementKind::glow};
  std::string name;
  bool enabled{true};
#define VECTO_LENS_FLARE_ELEMENT_MEMBER(MEMBER, DEFAULT, ...) double MEMBER{DEFAULT};
  VECTO_LENS_FLARE_ELEMENT_PROPERTIES(VECTO_LENS_FLARE_ELEMENT_MEMBER)
#undef VECTO_LENS_FLARE_ELEMENT_MEMBER
#define VECTO_LENS_FLARE_ELEMENT_INT_MEMBER(MEMBER, DEFAULT, ...) std::int32_t MEMBER{DEFAULT};
  VECTO_LENS_FLARE_ELEMENT_INTEGERS(VECTO_LENS_FLARE_ELEMENT_INT_MEMBER)
#undef VECTO_LENS_FLARE_ELEMENT_INT_MEMBER
  // Glow/Streak/Ghost Chain colour; the Lens Dirt Tint.
  Color color{255, 255, 255, 255};
  // Colour along the element, times Color (LF-7 generalised): along the Ghost Chain or
  // across the Lens Orbs (first ghost at offset 0), along each ray (0 at the light), over
  // a Glow's or a Chroma Fan's radius. Empty uses Color alone.
  std::vector<GradientStop> ramp;
  // Ghost Chain, Iris, Starburst: Blades, Roundness and Rotation come from the
  // FX's Aperture instead of the element's own values.
  bool use_aperture{};
  // Hoop: the arc faces the light (Arc Start..Arc End around the direction to the
  // light) and sweeps around the Lens Center with it; off, the arc stays put in the
  // frame (angles from the frame's right, clockwise). Textured: turns with the light's
  // angle. Ray kinds and Chroma Fan (LF-7): the Cone Direction is measured from the
  // light's direction around the Lens Center.
  bool face_light{true};
  // Response curves (brightness 0..1 over an input 0..1); empty is flat (no effect).
  std::vector<SplineProfilePoint> center_response, edge_response, angle_response;
  // The element's group (LF-2b); empty when ungrouped. Membership is structure.
  std::optional<Uuid> group;
  // Textured (LF-5): a document image drawn instead of the built-in Texture; empty uses
  // the library. A reference with Step keys at "lens_flare.element.<id>.image".
  std::optional<Uuid> image;
  friend bool operator==(const LensFlareElement&, const LensFlareElement&) = default;
};

// Element groups (LF-2b), one level deep. A group's Strength, Offset, Stretch and
// Tint act on what its members produce after layout; turning the group off mutes
// every member. The defaults are neutral (100 %, no offset, 100 % stretch, white),
// so grouping never changes the look until a group value moves. Stretch scales each
// member's distance from the light (spreads ghosts and rings along the flare axis);
// Offset moves the members in artboard units.
// MEMBER, DEFAULT, MINIMUM, MAXIMUM, LABEL, DISPLAY SCALE, SUFFIX
#define VECTO_LENS_FLARE_GROUP_PROPERTIES(V) \
  V(strength, 1., 0., 10., "Strength", 100., " %") \
  V(offset_x, 0., -100000., 100000., "Offset X", 1., " px") \
  V(offset_y, 0., -100000., 100000., "Offset Y", 1., " px") \
  V(stretch, 1., 0., 4., "Stretch", 100., " %")

inline constexpr std::size_t kLensFlareMaxGroups = 16;
struct LensFlareGroup final {
  Uuid id;
  std::string name;
  bool enabled{true};
#define VECTO_LENS_FLARE_GROUP_MEMBER(MEMBER, DEFAULT, ...) double MEMBER{DEFAULT};
  VECTO_LENS_FLARE_GROUP_PROPERTIES(VECTO_LENS_FLARE_GROUP_MEMBER)
#undef VECTO_LENS_FLARE_GROUP_MEMBER
  Color tint{255, 255, 255, 255};
  friend bool operator==(const LensFlareGroup&, const LensFlareGroup&) = default;
};

struct LensFlareSettings final {
  LensFlareSourceMode source_mode{LensFlareSourceMode::point};
  LensFlareShow show{LensFlareShow::image_and_flare};
  LensFlareDirtSource dirt_source{LensFlareDirtSource::generated};
  LensFlareFlickerStyle flicker_style{LensFlareFlickerStyle::smooth};
  LensFlareQuality quality{LensFlareQuality::exact};
  // The Library dirt source's lens-surface texture (LF-5).
  LensFlareSurface dirt_surface{LensFlareSurface::dusty};
  std::int32_t surface_seed{1};
  double surface_scale{1.};
  // Population lights (LF-4a): the member's colour replaces Light Color, its opacity
  // scales the light's brightness, its scale the light's Size (every element and the disc).
  bool use_member_color{true}, use_member_opacity{true}, use_member_size{};
  // Normalize (LF-6): a population's lights dim by the square root of their count, so
  // adding lights no longer washes out the frame.
  bool normalize{};
#define VECTO_LENS_FLARE_MEMBER(MEMBER, DEFAULT, ...) double MEMBER{DEFAULT};
  VECTO_LENS_FLARE_PROPERTIES(VECTO_LENS_FLARE_MEMBER)
#undef VECTO_LENS_FLARE_MEMBER
  Color light_color{255, 236, 214, 255};
  std::vector<LensFlareElement> elements;
  // Element groups in display order (LF-2b). A group's list position is where its
  // first member's row sits; empty groups list after every element.
  std::vector<LensFlareGroup> groups;
  friend bool operator==(const LensFlareSettings&, const LensFlareSettings&) = default;
};

// Light and Look values (the FX field table's patch).
struct LensFlarePatch final {
  std::optional<LensFlareSourceMode> source_mode;
  std::optional<LensFlareShow> show;
  std::optional<LensFlareDirtSource> dirt_source;
  std::optional<LensFlareFlickerStyle> flicker_style;
  std::optional<LensFlareQuality> quality;
  std::optional<LensFlareSurface> dirt_surface;
  std::optional<std::int32_t> surface_seed;
  std::optional<double> surface_scale;
  std::optional<bool> use_member_color, use_member_opacity, use_member_size, normalize;
#define VECTO_LENS_FLARE_MEMBER(MEMBER, ...) std::optional<double> MEMBER;
  VECTO_LENS_FLARE_PROPERTIES(VECTO_LENS_FLARE_MEMBER)
#undef VECTO_LENS_FLARE_MEMBER
  std::optional<Color> light_color;
  friend bool operator==(const LensFlarePatch&, const LensFlarePatch&) = default;
};

// One element's values (rename and enable included). Multi-selection maps the
// element by its ordinal when every selected FX has the same element count.
struct LensFlareElementPatch final {
  Uuid source_effect;
  Uuid element;
  std::optional<std::string> name;
  std::optional<bool> enabled;
#define VECTO_LENS_FLARE_ELEMENT_MEMBER(MEMBER, ...) std::optional<double> MEMBER;
  VECTO_LENS_FLARE_ELEMENT_PROPERTIES(VECTO_LENS_FLARE_ELEMENT_MEMBER)
#undef VECTO_LENS_FLARE_ELEMENT_MEMBER
#define VECTO_LENS_FLARE_ELEMENT_INT_MEMBER(MEMBER, ...) std::optional<std::int32_t> MEMBER;
  VECTO_LENS_FLARE_ELEMENT_INTEGERS(VECTO_LENS_FLARE_ELEMENT_INT_MEMBER)
#undef VECTO_LENS_FLARE_ELEMENT_INT_MEMBER
  std::optional<Color> color;
  std::optional<std::vector<GradientStop>> ramp;
  std::optional<bool> use_aperture;
  std::optional<bool> face_light;
  std::optional<std::vector<SplineProfilePoint>> center_response, edge_response, angle_response;
  // Textured (LF-5): the document image (empty: the built-in Texture).
  std::optional<std::optional<Uuid>> image;
  friend bool operator==(const LensFlareElementPatch&, const LensFlareElementPatch&) = default;
};

// Structural element edit (add, remove, duplicate, reorder, group, apply a look):
// the whole authored list of the source FX. Elements keeping an existing ID keep
// their tracks; removed elements leave dormant tracks restored by undo. `groups`
// replaces the group list (Group Selected, Ungroup, a look's empty list); without
// it the FX keeps its groups and the elements' group membership names them.
struct LensFlareElementsEdit final {
  Uuid source_effect;
  std::vector<LensFlareElement> elements;
  std::optional<std::vector<LensFlareGroup>> groups;
  friend bool operator==(const LensFlareElementsEdit&, const LensFlareElementsEdit&) = default;
};

// One group's values (rename and enable included). Multi-selection maps the group
// by its ordinal when every selected FX has the same group count.
struct LensFlareGroupPatch final {
  Uuid source_effect;
  Uuid group;
  std::optional<std::string> name;
  std::optional<bool> enabled;
#define VECTO_LENS_FLARE_GROUP_MEMBER(MEMBER, ...) std::optional<double> MEMBER;
  VECTO_LENS_FLARE_GROUP_PROPERTIES(VECTO_LENS_FLARE_GROUP_MEMBER)
#undef VECTO_LENS_FLARE_GROUP_MEMBER
  std::optional<Color> tint;
  friend bool operator==(const LensFlareGroupPatch&, const LensFlareGroupPatch&) = default;
};

// Mask-object occluders: drawn objects (or Fields) between the light and the camera,
// picked through the shared mask-source rule. Each slot has a stable ID so its object
// reference animates with Step keys at "lens_flare.occluder.<slot id>"; an empty
// slot occludes nothing. The FX's own Field layers are the Field occluders.
inline constexpr std::size_t kLensFlareMaxOccluders = 16;
struct LensFlareOccluder final {
  Uuid id;
  std::optional<Uuid> object;
  friend bool operator==(const LensFlareOccluder&, const LensFlareOccluder&) = default;
};
// Structural occluder edit for every selected Lens Flare FX: `add` appends a slot for
// each object an FX does not list yet; `remove` drops every slot holding one of those
// objects and `remove_slots` the slots with those IDs (an FX owning none is unchanged).
// Slots and their tracks are restored by undo.
struct LensFlareOccludersEdit final {
  std::vector<Uuid> add, remove, remove_slots;
  friend bool operator==(const LensFlareOccludersEdit&, const LensFlareOccludersEdit&) = default;
};
// One slot's object (the inspector's per-slot picker). Slot IDs never migrate to
// another FX: only the FX owning the slot changes.
struct LensFlareOccluderPatch final {
  Uuid slot;
  std::optional<Uuid> object;
  friend bool operator==(const LensFlareOccluderPatch&, const LensFlareOccluderPatch&) = default;
};
inline constexpr std::string_view kLensFlareOccluderPrefix = "lens_flare.occluder.";
[[nodiscard]] std::string lens_flare_occluder_field(const Uuid& slot);
[[nodiscard]] std::optional<Uuid> parse_lens_flare_occluder_field(std::string_view field);
// Slot IDs valid and unique, at most kLensFlareMaxOccluders slots, no object twice.
[[nodiscard]] bool valid_lens_flare_occluders(const std::vector<LensFlareOccluder>&) noexcept;
// Applies the structural edit; false when the result would be invalid.
[[nodiscard]] bool apply_lens_flare_occluders_edit(std::vector<LensFlareOccluder>&, const LensFlareOccludersEdit&);

// The kinds an attribute acts on: one bit per LensFlareElementKind.
enum class LensFlareFamily : std::uint32_t {
  glow = 1u << 0, streak = 1u << 1, ghost_chain = 1u << 2, lens_dirt = 1u << 3,
  // Glow, Streak, Ghost Chain, Multi-Streak, Iris and Image Ghost (the families Dirt Influence acts on).
  dirt_kinds = (1u << 0) | (1u << 1) | (1u << 2) | (1u << 6) | (1u << 7) | (1u << 17),
  all = (1u << kLensFlareElementKinds) - 1u
};
struct LensFlareProperty final {
  std::string_view id, label;
  double minimum, maximum, default_value, display_scale;
  std::string_view suffix;
  double LensFlareSettings::*member;
  std::optional<double> LensFlarePatch::*patch;
};
struct LensFlareElementProperty final {
  std::string_view field, label; // field: the member name inside an element address
  double minimum, maximum, default_value, display_scale;
  std::string_view suffix;
  LensFlareFamily family;
  double LensFlareElement::*member;
  std::optional<double> LensFlareElementPatch::*patch;
};
struct LensFlareElementInteger final {
  std::string_view field, label;
  std::int32_t minimum, maximum, default_value;
  LensFlareFamily family;
  std::int32_t LensFlareElement::*member;
  std::optional<std::int32_t> LensFlareElementPatch::*patch;
};
// Ids are "lens_flare.<member>".
[[nodiscard]] std::span<const LensFlareProperty> lens_flare_properties() noexcept;
[[nodiscard]] const LensFlareProperty* find_lens_flare_property(std::string_view id) noexcept;
[[nodiscard]] std::span<const LensFlareElementProperty> lens_flare_element_properties() noexcept;
[[nodiscard]] std::span<const LensFlareElementInteger> lens_flare_element_integers() noexcept;
[[nodiscard]] bool lens_flare_family_applies(LensFlareFamily, LensFlareElementKind) noexcept;
// The element's default value of a property for its kind (a new element's value,
// used by reset): Amount and Occlusion Response differ per kind.
[[nodiscard]] double lens_flare_element_default(LensFlareElementKind, const LensFlareElementProperty&);
// Offset X/Y act in Object mode, Position X/Y in Point mode; the dirt generator
// values act with a Generated dirt source, "lens_flare.dirt_image" with Image.
[[nodiscard]] bool lens_flare_property_applies(const LensFlareSettings&, std::string_view property) noexcept;

// Element addresses inside the FX: "lens_flare.element.<id>.<field>" and the
// ramp stop channels "lens_flare.element.<id>.stop.<stop id>.offset|color".
inline constexpr std::string_view kLensFlareElementPrefix = "lens_flare.element.";
[[nodiscard]] std::string lens_flare_element_field(const Uuid& element, std::string_view field);
[[nodiscard]] std::string lens_flare_ramp_stop_field(const Uuid& element, const Uuid& stop, std::string_view field);
// A response curve point: "lens_flare.element.<id>.<curve>.point.<point id>.<coordinate>"
// (coordinates of profile_animation_fields.inc).
struct LensFlareElementAddress final {
  Uuid element;
  std::string_view field;           // member name, "offset"/"color" for a stop, the curve for a point
  std::optional<Uuid> stop;
  std::optional<Uuid> point;
  std::string_view coordinate;      // a curve point's coordinate
};
[[nodiscard]] std::optional<LensFlareElementAddress> parse_lens_flare_element_field(std::string_view field);
// "lens_flare.element.<id>.image": a Textured element's image reference (LF-5).
[[nodiscard]] bool lens_flare_element_image_field(std::string_view field);
[[nodiscard]] std::string lens_flare_curve_point_field(const Uuid& element, std::string_view curve, const Uuid& point,
                                                       std::string_view coordinate);

// Group channels (LF-2b): "lens_flare.group.<id>.<field>" for the group values,
// "enabled" and "tint" (lens_flare_groups.cpp).
inline constexpr std::string_view kLensFlareGroupPrefix = "lens_flare.group.";
struct LensFlareGroupProperty final {
  std::string_view field, label;
  double minimum, maximum, default_value, display_scale;
  std::string_view suffix;
  double LensFlareGroup::*member;
  std::optional<double> LensFlareGroupPatch::*patch;
};
[[nodiscard]] std::span<const LensFlareGroupProperty> lens_flare_group_properties() noexcept;
[[nodiscard]] std::string lens_flare_group_field(const Uuid& group, std::string_view field);
struct LensFlareGroupAddress final {
  Uuid group;
  std::string_view field;
};
[[nodiscard]] std::optional<LensFlareGroupAddress> parse_lens_flare_group_field(std::string_view field);
// Element or group channel (the FX-relative addresses visited by element ID or group ID).
[[nodiscard]] bool is_lens_flare_component_field(std::string_view field) noexcept;
[[nodiscard]] bool valid_lens_flare_group(const LensFlareGroup&) noexcept;
// A fresh neutral group with a new ID.
[[nodiscard]] LensFlareGroup make_lens_flare_group(std::string name);
// False when the group is missing or the result would be invalid.
[[nodiscard]] bool apply_lens_flare_group_patch(LensFlareSettings&, const LensFlareGroupPatch&);
// Group Selected: the named elements join a new group (returned) and move together to
// the first one's place, in list order. Empty when fewer than one element is named,
// an element is unknown or the group limit is reached.
[[nodiscard]] std::optional<Uuid> group_lens_flare_elements(LensFlareSettings&, std::span<const Uuid> elements,
                                                            std::string name = "Group");
// Ungroup: the members stay where they are, ungrouped; the group is removed.
[[nodiscard]] bool ungroup_lens_flare(LensFlareSettings&, const Uuid& group);
[[nodiscard]] const LensFlareGroup* find_lens_flare_group(const LensFlareSettings&, const Uuid& group) noexcept;

// Response curves (LF-2a): each scales an element's brightness by its value at an
// input that follows the light. Center Distance: the light's distance from the Lens
// Center over the half frame diagonal (0 at the centre, 1 at a corner). Edge
// Trigger: 0 well inside the frame, 0.5 on its edge, 1 a quarter frame outside.
// Light Angle: the light's direction around the Lens Center, 0..1 counter-clockwise
// from the right. Values are 0..1 (1 = unchanged), positions 0..1.
inline constexpr std::size_t kLensFlareMaxCurvePoints = 16;
struct LensFlareCurve final {
  std::string_view field, label, input;
  std::vector<SplineProfilePoint> LensFlareElement::*member;
  std::optional<std::vector<SplineProfilePoint>> LensFlareElementPatch::*patch;
};
[[nodiscard]] std::span<const LensFlareCurve> lens_flare_curves() noexcept;
[[nodiscard]] const LensFlareCurve* find_lens_flare_curve(std::string_view field) noexcept;
// Empty, or 2..kLensFlareMaxCurvePoints points from position 0 to 1 with values in 0..1.
[[nodiscard]] bool valid_lens_flare_curve(const std::vector<SplineProfilePoint>&) noexcept;
// The flat curve a response editor starts from (value 1 everywhere).
[[nodiscard]] std::vector<SplineProfilePoint> flat_lens_flare_curve();
// The three curve inputs for a light, Lens Center and frame (artboard units).
[[nodiscard]] std::array<double, 3> lens_flare_curve_inputs(Point light, Point center, Rect frame) noexcept;
// The product of the element's curves at the inputs; exactly 1 when every curve is empty.
[[nodiscard]] double lens_flare_curve_gain(const LensFlareElement&, const std::array<double, 3>& inputs) noexcept;
// Whether the element's kind uses Use Lens Aperture (Ghost Chain, Iris, Starburst,
// Lens Orbs).
[[nodiscard]] bool lens_flare_uses_aperture(LensFlareElementKind) noexcept;
// Whether the element's kind draws a Texture and a document `image` (Textured; inside
// the ghosts of Ghost Chain, Iris and Lens Orbs, LF-7).
[[nodiscard]] bool lens_flare_uses_texture(LensFlareElementKind) noexcept;
// Whether the element's kind has Face Light (Hoop; Textured: turns with the light's angle;
// the ray kinds and Chroma Fan: their cone follows the light, LF-7).
[[nodiscard]] bool lens_flare_faces_light(LensFlareElementKind) noexcept;
// The attribute's label on an element of the kind: the table's label, except where a
// kind reads it differently (LF-7: Variation is a ray kind's Length Jitter, Inner
// Radius a Glow's Inner Hole, the cone a Chroma Fan's own Direction / Spread).
[[nodiscard]] std::string_view lens_flare_element_label(LensFlareElementKind, const LensFlareElementProperty&) noexcept;

// Deterministic time functions over absolute artboard seconds (direct seek equals
// playback). Flicker multiplies the whole flare: 1 - flicker * noise; Shimmer the
// element (and each of its instances with its own phase).
[[nodiscard]] double lens_flare_flicker_gain(const LensFlareSettings&, double seconds) noexcept;
[[nodiscard]] double lens_flare_shimmer_gain(double amount, double speed, std::uint32_t seed, double seconds) noexcept;
// Whether the flare changes over time without keys (Flicker, Shimmer, Sparkle twinkle,
// moving Shimmer rays).
[[nodiscard]] bool lens_flare_time_driven(const LensFlareSettings&) noexcept;

// Occlusion: the only Field target of a Lens Flare FX. Its Field layers are
// occluders (what blocks the light) and never change a parameter value.
inline constexpr std::string_view kLensFlareOcclusionTarget = "lens_flare.occlusion";
inline constexpr std::string_view kLensFlareOcclusionLabel = "Occlusion";

[[nodiscard]] bool valid_lens_flare_element(const LensFlareElement&) noexcept;
[[nodiscard]] bool valid_lens_flare(const LensFlareSettings&) noexcept;
void apply_lens_flare_patch(LensFlareSettings&, const LensFlarePatch&);
// False when the element is missing or the result would be invalid.
[[nodiscard]] bool apply_lens_flare_element_patch(LensFlareSettings&, const LensFlareElementPatch&);
// A fresh element of a family with a new ID and its family's default name.
[[nodiscard]] LensFlareElement make_lens_flare_element(LensFlareElementKind);
// The same element with fresh element and ramp stop IDs.
[[nodiscard]] LensFlareElement duplicate_lens_flare_element(const LensFlareElement&);

// Starter looks. Applying one replaces the elements and the Look macros; it keeps
// the Light Source (mode, position, offsets, colour, size) and the Lens Center.
// Star Burst, Crystal Sparkle and Vintage Prime (LF-2a) showcase the newer kinds.
enum class LensFlareLook : std::uint8_t {
  clean_spherical, anamorphic_night, desert_sun, hyperdrive, subtle_glint, star_burst, crystal_sparkle, vintage_prime
};
inline constexpr std::array<std::string_view, 8> lens_flare_look_names{
    "clean_spherical", "anamorphic_night", "desert_sun", "hyperdrive", "subtle_glint", "star_burst",
    "crystal_sparkle", "vintage_prime"};
inline constexpr std::array<std::string_view, 8> lens_flare_look_labels{
    "Clean Spherical", "Anamorphic Night", "Desert Sun", "Hyperdrive", "Subtle Glint", "Star Burst",
    "Crystal Sparkle", "Vintage Prime"};
[[nodiscard]] std::optional<LensFlareLook> parse_lens_flare_look(std::string_view) noexcept;
struct LensFlareLookValues final {
  LensFlarePatch look; // the Look macros only
  std::vector<LensFlareElement> elements;
};
[[nodiscard]] LensFlareLookValues lens_flare_look(LensFlareLook);
// The look whose elements and macros the settings still match (by values, not IDs).
[[nodiscard]] std::optional<LensFlareLook> matching_lens_flare_look(const LensFlareSettings&);
// The look the settings were built from: the matching look, else the look whose
// element list they still follow (the same kinds and names in order) after edits of
// values, such as Variations takes. None for a custom element list.
[[nodiscard]] std::optional<LensFlareLook> reference_lens_flare_look(const LensFlareSettings&);
// A new FX starts as Clean Spherical.
[[nodiscard]] LensFlareSettings default_lens_flare();

// Variations: a seeded take of a look, the same elements (and IDs, so their tracks
// stay attached) with varied character: hues, ghost spacing and count, ray counts,
// rotations, chromatic spread, ring radii, amounts and seeds, while Size and
// Intensity stay in a narrow band. Takes vary from the reference look's own values
// (reference_lens_flare_look; element names, enable states, groups and response
// curves stay the settings'), so repeated takes never drift; a custom element list
// varies from the given values. Every distribution is symmetric around its base.
// Light Source, Lens Center, Aperture, occluders and animation are untouched; the
// same settings and seed give the same take.
[[nodiscard]] LensFlareLookValues vary_lens_flare_look(const LensFlareSettings&, std::uint32_t seed);
} // namespace vecto::core
