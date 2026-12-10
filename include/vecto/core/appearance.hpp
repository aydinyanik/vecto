#pragma once
#include "vecto/core/fx_branch_source.hpp"
#include "vecto/core/effect_types.hpp"
#include "vecto/core/audio_fx.hpp"
#include "vecto/core/auto_gain.hpp"
#include "vecto/core/hsv_curves.hpp"
#include "vecto/core/masking.hpp"
#include "vecto/core/neighborhood_filter.hpp"
#include "vecto/core/transition.hpp"
#include "vecto/core/slice.hpp"
#include "vecto/core/kaleidoscope.hpp"
#include "vecto/core/coordinate_space.hpp"
#include "vecto/core/recursive_repeat.hpp"
#include "vecto/core/effect_group.hpp"
#include "vecto/core/effect_wrap.hpp"
#include "vecto/core/copy_on_write.hpp"
#include "vecto/core/lens_blur.hpp"
#include "vecto/core/light_effect.hpp"
#include "vecto/core/temporal_shift.hpp"
#include "vecto/core/datamosh.hpp"
#include "vecto/core/organic_flow.hpp"
#include "vecto/core/ink_bleed.hpp"
#include "vecto/core/raster_transform.hpp"
#include "vecto/core/merge_effect.hpp"
#include "vecto/core/object_image_effect.hpp"
#include "vecto/core/combine_channels_effect.hpp"
#include "vecto/core/corner_pin.hpp"
#include "vecto/core/lens_distortion.hpp"
#include "vecto/core/swirl.hpp"
#include "vecto/core/morphology.hpp"
#include "vecto/core/channel_shuffle.hpp"
#include "vecto/core/posterize.hpp"
#include "vecto/core/threshold.hpp"
#include "vecto/core/invert_colors.hpp"
#include "vecto/core/ocio_effect.hpp"
#include "vecto/core/kuwahara.hpp"
#include "vecto/core/sharpen.hpp"
#include "vecto/core/round_corners.hpp"
#include "vecto/core/stroke_fx.hpp"
#include "vecto/core/distance_fx.hpp"
#include "vecto/core/curvature_fx.hpp"
#include "vecto/core/ambient_occlusion_fx.hpp"
#include "vecto/core/flood_fill_fx.hpp"
#include "vecto/core/video_denoise.hpp"
#include "vecto/core/compression_cleanup.hpp"
#include "vecto/core/ink_lines.hpp"
#include "vecto/core/deflicker.hpp"
#include "vecto/core/fx_baker.hpp"
#include "vecto/core/flow_blur.hpp"
#include "vecto/core/reaction_diffusion.hpp"
#include "vecto/core/lenia.hpp"
#include "vecto/core/crosshatch.hpp"
#include "vecto/core/display_effect.hpp"
#include "vecto/core/seamless_blend.hpp"
#include "vecto/core/refine_matte.hpp"
#include "vecto/core/sdf_blend_effect.hpp"
#include "vecto/core/vignette_effect.hpp"
#include "vecto/core/nan_cleanup_effect.hpp"
#include "vecto/core/color_simplify.hpp"
#include "vecto/core/remove_small_details.hpp"
#include "vecto/core/edge_smoothing.hpp"
#include "vecto/core/mosaic.hpp"
#include "vecto/core/halftone_fx.hpp"
#include "vecto/core/color_adjustments.hpp"
#include "vecto/core/shadows_highlights.hpp"
#include "vecto/core/delta_keyer.hpp"
#include "vecto/core/gradient_map.hpp"
#include "vecto/core/normal_map.hpp"
#include "vecto/core/st_map.hpp"
#include "vecto/core/procedural_texture.hpp"
#include "vecto/core/focus_blur.hpp"
#include "vecto/core/surface_map.hpp"
#include "vecto/core/spectral_refraction.hpp"
#include "vecto/core/light_wrap.hpp"
#include "vecto/core/tone.hpp"
#include "vecto/core/rain_drops.hpp"
#include "vecto/core/speed_lines.hpp"
#include "vecto/core/lens_flare.hpp"
#include "vecto/core/fragment_shift.hpp"
#include "vecto/core/databend.hpp"
#include "vecto/core/pixel_sort.hpp"
#include "vecto/core/bevel.hpp"
#include "vecto/core/contour_lines.hpp"
#include "vecto/core/dither_filter.hpp"
#include "vecto/core/projected_shadow_edge.hpp"
#include "vecto/core/effector_field_intent.hpp"

#include "vecto/core/blend_mode.hpp"
#include "vecto/core/chromatic_aberration.hpp"
#include "vecto/core/blend_color_space.hpp"
#include "vecto/core/brush.hpp"
#include "vecto/core/document_materials.hpp"
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/material.hpp"
#include "vecto/core/noise_texture.hpp"
#include "vecto/core/appearance_part.hpp"

#include <algorithm>
#include <utility>
#include <array>
#include <cstdint>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {

enum class AppearanceEntryKind : std::uint8_t { fill, stroke };
enum class StrokeAlignment : std::uint8_t { inside, center, outside };
enum class StrokeJoin : std::uint8_t { miter, round, bevel };
// graph_node: a Rasterize node's fills (procedural-materials.md 4.1); the target's id is the
// object carrying the graph, which owns their tracks, and `node` is the Rasterize node.
enum class AppearanceOwnerKind : std::uint8_t { base, style_definition, graph_node };

// Position is normalized over the referenced authored contour. An empty contour
// supplies the shared profile; a contour-specific profile overrides it locally.
// Left/right are nonnegative multipliers of half the authored base width.
struct StrokeWidthKnot final {
  Uuid id;
  double position{};
  double left{1.0};
  double right{1.0};
  Uuid contour{};
  friend bool operator==(const StrokeWidthKnot&, const StrokeWidthKnot&) = default;
};

inline bool has_contour_width_profile(const std::vector<StrokeWidthKnot>& profile,
                                      const Uuid& contour) {
  return !contour.empty() && std::ranges::any_of(profile,
      [&](const auto& knot) { return knot.contour == contour; });
}

struct StrokeDashPart final {
  double length{4.0};
  Uuid id{make_uuid_v7()};
  friend bool operator==(const StrokeDashPart&, const StrokeDashPart&) = default;
};
// Transient row selection: resolved to each owner's stable dash ID by the command.
struct StrokeDashEdit final {
  std::size_t index{};
  double length{};
  friend bool operator==(const StrokeDashEdit&, const StrokeDashEdit&) = default;
};
inline std::vector<double> stroke_dash_values(const std::vector<StrokeDashPart>& parts) {
  std::vector<double> values; values.reserve(parts.size());
  for(const auto& part:parts) values.push_back(part.length);
  return values;
}

struct AppearanceEntry final {
  Uuid id;
  AppearanceEntryKind kind{AppearanceEntryKind::fill};
  AppearancePart part{AppearancePart::all};
  bool enabled{true};
  Color color{76, 141, 255, 255};
  double stroke_width{3.0};
  std::vector<StrokeWidthKnot> stroke_width_profile;
  double stroke_pressure_influence{0.0};
#define BRUSH_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "vecto/core/brush_fields.inc"
#undef BRUSH_FIELD
  // Brush dabs blend toward this color by brush_secondary_mix and its mapping.
  Color brush_secondary_color{kBrushSecondaryColorDefault};
  std::vector<BrushArtShape> brush_art;
  SharedBrushBehavior brush_behavior;
  StrokeAlignment stroke_alignment{StrokeAlignment::center};
  StrokeCap stroke_cap{StrokeCap::round};
  bool stroke_fit_endpoints{false};
  StrokeJoin stroke_join{StrokeJoin::miter};
  double miter_limit{4.0};
  std::vector<StrokeDashPart> dash_pattern;
  double dash_offset{};
  double opacity{1.0};
  AppearanceBlendMode blend_mode{AppearanceBlendMode::normal};
  bool overprint{};  // Print intent: overprint instead of knocking out (PDF /op, /OP).
  FillMaterialIntent material;
  std::optional<PathLengthMaterialIntent> path_length_material;
  friend bool operator==(const AppearanceEntry&, const AppearanceEntry&) = default;
};

struct AppearanceTarget final {
  AppearanceTarget() = default;
  AppearanceTarget(AppearanceOwnerKind owner_kind, Uuid owner_id, Uuid rasterize_node = {})
      : kind(owner_kind), id(std::move(owner_id)), node(std::move(rasterize_node)) {}
  AppearanceOwnerKind kind{AppearanceOwnerKind::base};
  Uuid id;
  Uuid node;  // graph_node only: the Rasterize node
  friend bool operator==(const AppearanceTarget&, const AppearanceTarget&) = default;
};

struct AppearanceProperties final {
  std::optional<bool> enabled{};
  std::optional<Color> color{};
  std::optional<double> stroke_width{};
  std::optional<std::vector<StrokeWidthKnot>> stroke_width_profile{};
  std::optional<double> stroke_pressure_influence{};
#define BRUSH_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) std::optional<TYPE> MEMBER{};
#include "vecto/core/brush_fields.inc"
#undef BRUSH_FIELD
  std::optional<Color> brush_secondary_color{};
  std::optional<std::vector<BrushArtShape>> brush_art{};
  std::optional<BrushBehavior> brush_behavior{};
  std::vector<BrushComponentEdit> brush_edits{};
  std::vector<BrushStructureEdit> brush_structure{};
  std::optional<StrokeAlignment> stroke_alignment{};
  std::optional<StrokeCap> stroke_cap{};
  std::optional<bool> stroke_fit_endpoints{};
  std::optional<StrokeJoin> stroke_join{};
  std::optional<double> miter_limit{};
  // Full numeric replacement retains existing row identities, appending/truncating
  // the tail. It is not an identity-reordering operation.
  std::optional<std::vector<double>> dash_pattern{};
  std::optional<StrokeDashEdit> dash_edit{};
  std::optional<std::int32_t> dash_count_delta{};
  std::optional<double> dash_offset{};
  std::optional<double> opacity{};
  std::optional<AppearanceBlendMode> blend_mode{};
  std::optional<bool> overprint{};
  friend bool operator==(const AppearanceProperties&, const AppearanceProperties&) = default;
};

struct AppearanceEntrySelection final {
  AppearanceTarget target;
  Uuid entry;
  friend bool operator==(const AppearanceEntrySelection&,
                         const AppearanceEntrySelection&) = default;
};

struct PathGradientStopSelection final {
  AppearanceEntrySelection appearance;
  Uuid stop;
  friend bool operator==(const PathGradientStopSelection&,
                         const PathGradientStopSelection&) = default;
};

[[nodiscard]] constexpr bool uses_effect_color_ramp(EffectType type) noexcept {
  return type == EffectType::noise || type == EffectType::light_rays || type == EffectType::gradient_map ||
      type == EffectType::lenia || type == EffectType::stroke;
}
// Grid simulations (Reaction Diffusion, Lenia): grown on an owner-local grid by the shared
// replay, with Live/Timeline modes, Freeze and Field maps baked onto the grid.
[[nodiscard]] constexpr bool is_grid_simulation(EffectType type) noexcept {
  return type == EffectType::reaction_diffusion || type == EffectType::lenia;
}
// A grid simulation in Live mode: it runs on the canvas and takes its Fields per frame.
template <class Effect>
[[nodiscard]] bool grid_simulation_live(const Effect& effect) noexcept {
  if (effect.type == EffectType::reaction_diffusion) return effect.reaction_diffusion.mode == ReactionDiffusionMode::live;
  if (effect.type == EffectType::lenia) return effect.lenia.mode == ReactionDiffusionMode::live;
  return false;
}
[[nodiscard]] constexpr bool is_radiance_effect(EffectType type) noexcept {
  return type == EffectType::exponential_glow || type == EffectType::bloom || type == EffectType::halation || type == EffectType::streaks || type == EffectType::light_rays || type == EffectType::spectral_refraction;
}
[[nodiscard]] constexpr bool is_highlight_effect(EffectType type) noexcept { return type == EffectType::bloom || type == EffectType::halation || type == EffectType::streaks; }
[[nodiscard]] constexpr bool light_property_supported(EffectType type,std::string_view property) noexcept {
#define LIGHT_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH, APPLIES) if (property==#MEMBER) return APPLIES;
#include "light_effect_fields.inc"
#undef LIGHT_FIELD
  return false;
}
[[nodiscard]] constexpr bool projected_property_supported(EffectType type,std::string_view property) noexcept {
  return type==EffectType::projected_shadow || (type==EffectType::light_rays &&
      (property=="projected_light_x" || property=="projected_light_y" || property=="projected_length" ||
       property=="projected_rotation" || property=="projected_spread_angle" || property=="projected_fade" || property=="projected_perspective"));
}
inline bool effect_container(EffectType type) noexcept { return type == EffectType::group || type == EffectType::mask || type == EffectType::step; }
// Object motion moves the current picture along sampled transforms. Deformation also
// evaluates shape and look again inside the shutter (FX-012).
enum class MotionBlurMode : std::uint8_t { object_motion, deformation };
[[nodiscard]] inline std::string_view motion_blur_mode_name(MotionBlurMode value) noexcept {
  switch (value) {
    case MotionBlurMode::object_motion: return "object_motion";
    case MotionBlurMode::deformation: return "deformation";
  }
  return {};
}
[[nodiscard]] inline std::optional<MotionBlurMode> parse_motion_blur_mode(std::string_view value) noexcept {
  if (value == "object_motion") return MotionBlurMode::object_motion;
  if (value == "deformation") return MotionBlurMode::deformation;
  return std::nullopt;
}
enum class MotionBlurRendering : std::uint8_t { anchored, physical_shutter };
[[nodiscard]] inline std::string_view motion_blur_rendering_name(MotionBlurRendering value) noexcept {
  switch (value) {
    case MotionBlurRendering::anchored: return "anchored";
    case MotionBlurRendering::physical_shutter: return "physical_shutter";
  }
  return {};
}
[[nodiscard]] inline std::optional<MotionBlurRendering> parse_motion_blur_rendering(std::string_view value) noexcept {
  if (value == "anchored") return MotionBlurRendering::anchored;
  if (value == "physical_shutter") return MotionBlurRendering::physical_shutter;
  return std::nullopt;
}

enum class EchoContent : std::uint8_t { fill_only, stroke_only, fill_and_stroke };
[[nodiscard]] inline std::string_view echo_content_name(EchoContent value) noexcept {
  switch (value) {
    case EchoContent::fill_only: return "fill_only";
    case EchoContent::stroke_only: return "stroke_only";
    case EchoContent::fill_and_stroke: return "fill_and_stroke";
  }
  return {};
}
[[nodiscard]] inline std::optional<EchoContent> parse_echo_content(std::string_view value) noexcept {
  for (auto mode : {EchoContent::fill_only, EchoContent::stroke_only, EchoContent::fill_and_stroke})
    if (echo_content_name(mode) == value) return mode;
  return std::nullopt;
}
enum class RadialBlurMode : std::uint8_t { spin, zoom };
enum class FilmGrainMapping : std::uint8_t { object, canvas };
enum class EffectColorChannel : std::uint8_t { master, red, green, blue, alpha };

[[nodiscard]] constexpr bool supports_shadow_offset(EffectType type) noexcept {
  return type == EffectType::drop_shadow || type == EffectType::inner_shadow ||
      type == EffectType::projected_shadow;
}

// Bevel / Emboss and Stroke are Light & Shadow FX without the shared shadow color,
// radius, spread or canvas radius handles of shadows and glows.
[[nodiscard]] constexpr bool light_effect_without_shadow(EffectType type) noexcept {
  return type == EffectType::bevel_emboss || type == EffectType::stroke;
}

[[nodiscard]] constexpr EffectBlendMode default_effect_blend_mode(EffectType type) noexcept {
  if (is_radiance_effect(type) || type == EffectType::lens_flare) return EffectBlendMode::add;
  if (supports_shadow_offset(type))
    return EffectBlendMode::multiply;
  if (type == EffectType::outer_glow || type == EffectType::inner_glow || type == EffectType::light_wrap)
    return EffectBlendMode::screen;
  // Noise starts Normal (owner, 2026-11-14): it shows its noise as authored.
  return type == EffectType::film_grain ? EffectBlendMode::soft_light : EffectBlendMode::normal;
}

[[nodiscard]] constexpr Color default_effect_shadow_color(EffectType type) noexcept {
  if (is_radiance_effect(type)) return Color{255, 255, 255, 255};
  return type == EffectType::outer_glow || type == EffectType::inner_glow
      ? Color{255, 204, 96, 255} : Color{0, 0, 0, 255};
}

struct EffectLevelsChannel final {
  double input_black{};
  double input_white{1.0};
  double gamma{1.0};
  double output_black{};
  double output_white{1.0};
  friend bool operator==(const EffectLevelsChannel&,
                         const EffectLevelsChannel&) = default;
};

struct EffectLevelsSettings final {
  // Master follows the individual RGB transfers; Alpha is independent and linear.
  std::array<EffectLevelsChannel, 5> channels{};
  friend bool operator==(const EffectLevelsSettings&,
                         const EffectLevelsSettings&) = default;
};

struct EffectCurvesSettings final {
  // Master follows the individual RGB curves; Alpha is independent. Every curve is a
  // monotonic-x cubic Bézier profile with stable point identities.
  std::array<std::vector<SplineProfilePoint>, 5> channels;
  friend bool operator==(const EffectCurvesSettings&,
                         const EffectCurvesSettings&) = default;
};

struct EffectEntry final {
  AutoGainSettings auto_gain;
  HsvCurvesSettings hsv;
  MaskSettings mask;
  std::optional<Uuid> mask_source, mask_target;
  double opacity{1.0};
  std::vector<FieldAssignment> fields;
  Uuid id;
  // Group containment is acyclic and local to this Style definition.
  std::optional<Uuid> group;
  std::string group_name{"FX Group"};
  EffectGroupInput group_input{EffectGroupInput::parent_input};
  EffectGroupComposition group_composition{EffectGroupComposition::composite_branch};
  double group_opacity{1.0};
  // More than one iteration runs a group's children once per pass; FX Groups keep only the last pass by default.
  RepeatIntent repeat{.iterations = 1, .output = RepeatOutput::last};
  // An FX Graph's node graph (fx_graph.hpp); unset on every other kind. Shared until written.
  detail::CowValue<NodeGraphTag> graph;
  bool effect_only{};
  EffectType type{EffectType::gaussian_blur};
  std::string type_discriminator{"gaussian_blur"};
  std::uint32_t version{2};
  bool enabled{true};

  // Spatial parameters are authored in owner-local document units.
  double blur_radius{12.0};
  LensBlurSettings lens;
  std::optional<Uuid> lens_source;
  BlendColorSpace blur_color_space{BlendColorSpace::linear_srgb};
  // Blur FX: keep the input alpha so the blur only mixes colors inside the existing coverage.
  bool blur_protect_alpha{};
#define PROJECTED_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "projected_shadow_fields.inc"
#undef PROJECTED_FIELD
#define LIGHT_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH, APPLIES) TYPE MEMBER{DEFAULT};
#include "light_effect_fields.inc"
#undef LIGHT_FIELD
  double directional_distance{24.0};
  double directional_angle{};
  RadialBlurMode radial_blur_mode{RadialBlurMode::spin};
  bool radial_blur_sharp{};
  double radial_blur_distance{24.0};
  // Owner-local offsets from the unpadded source bounds' center.
  double radial_blur_center_x{};
  double radial_blur_center_y{};
  std::optional<Uuid> path_blur_source;
  double path_blur_distance{24.0};
  double path_blur_radius{18.0};
  double path_blur_strength{1.0};

  // Procedural Film Grain is deterministic and alpha-preserving. Object
  // mapping follows the styled owner; Canvas mapping uses document space.
  double film_grain_amount{0.25};
  double film_grain_size{1.5};
  double film_grain_roughness{0.5};
  double film_grain_softness{0.1};
  bool film_grain_monochromatic{true};
  double film_grain_color_amount{0.3};
  double film_grain_shadows{0.75};
  double film_grain_midtones{1.0};
  double film_grain_highlights{0.65};
  std::int32_t film_grain_seed{};
  double film_grain_evolution{};
  FilmGrainMapping film_grain_mapping{FilmGrainMapping::object};
  // Inside a Pattern the grain repeats with the tile (Mapping no longer applies).
  bool film_grain_seamless{true};

  // Nondestructive raster displacement uses two decorrelated samples from the
  // canonical noise signal. Amount is authored in owner-local document units.
  Point noise_deform_amount{12.0, 12.0};
  ScalarNoiseSettings noise_deform_noise;
  NoiseTextureSettings noise_texture;
  BlendColorSpace ramp_interpolation{BlendColorSpace::oklch};
  bool ramp_longest_hue_route{};
  // Structural sampling intent shared by Noise, Gradient Map, Light Rays and Contour.
  std::optional<SampledGradientIntent> ramp_sampling{};
  GradientMapSettings gradient_map;

  // Stylize parameters are authored in owner-local document units. Pixelate's
  // grid is anchored to the source bounds; chromatic channels move oppositely
  // along the authored direction.
  double pixelate_size{12.0};
  // Switch (FX Graph node): the image input passed on; wraps over the inputs up to the
  // last connected one.
  std::uint32_t switch_index{};
  MorphologySettings morphology;
  NeighborhoodSettings neighborhood;
  TransitionSettings transition;
  SliceSettings slice;
  KaleidoscopeSettings kaleidoscope;
  CoordinateSpaceSettings coordinate_space;
  RecursiveRepeatSettings recursive_repeat;
  std::optional<Uuid> coordinate_space_source;
  TemporalShiftSettings temporal_shift;
  DatamoshSettings datamosh;
  OrganicFlowSettings organic_flow;
  InkBleedSettings ink_bleed;
  RasterTransformSettings transform;
  // FX Graph Merge (docs/features/fx-graph.md, section 14); Front uses `transform`.
  MergeSettings merge;
  // Object Image (object graph node, procedural-materials.md 4.1): what it reads of
  // `object_image_source` (empty: the object carrying the graph).
  ObjectImageSettings object_image;
  std::optional<Uuid> object_image_source;
  // Combine Channels (graph node, procedural-materials.md 4.1): the channel each input gives.
  CombineChannelsSettings combine_channels;
  // Rasterize (object graph node): the fills and strokes its geometry is drawn with. Their
  // tracks are appearance.entry.<entry>.* on the object carrying the graph.
  std::vector<AppearanceEntry> rasterize_appearance;
  CornerPinSettings corner_pin;
  LensDistortionSettings lens_distortion;
  SwirlSettings swirl;
  ChannelShuffleSettings channel_shuffle;
  PosterizeSettings posterize;
  ThresholdSettings threshold;
  InvertColorsSettings invert_colors;
  OcioEffectSettings ocio;
  RoundCornersSettings round_corners;
  StrokeFxSettings stroke;
  DistanceSettings distance;
  CurvatureFxSettings curvature;
  AmbientOcclusionSettings ambient_occlusion;
  FloodFillSettings flood_fill;
  KuwaharaSettings kuwahara; SharpenSettings sharpen; VideoDenoiseSettings video_denoise; SeamlessBlendSettings seamless_blend;
  ReactionDiffusionSettings reaction_diffusion;
  LeniaSettings lenia;
  FlowBlurSettings flow_blur; CompressionCleanupSettings compression_cleanup; InkLinesSettings ink_lines;
  DeflickerSettings deflicker;
  NanCleanupSettings nan_cleanup;
  FxBakerSettings fx_baker;
  CrosshatchSettings crosshatch;
  DisplaySettings display;
  SdfBlendSettings sdf_blend;
  VignetteSettings vignette;
  std::optional<Uuid> vignette_source;
  ColorSimplifySettings color_simplify;
  RemoveSmallDetailsSettings remove_small_details;
  EdgeSmoothingSettings edge_smoothing;
  MosaicSettings mosaic;
  HalftoneFxSettings halftone;
  // Shape Set marks, in their authored order: vector objects (structural, not keyed).
  std::vector<Uuid> halftone_shapes;
  ColorReplaceSettings color_replace;
  DeltaKeyerSettings delta_keyer;
  std::optional<Uuid> keyer_clean_plate, keyer_solid_source, keyer_garbage_source;
  TemperatureTintSettings temperature_tint;
  ShadowsHighlightsSettings shadows_highlights;
  Color unmultiply_color{0, 0, 0, 255};
  Color overlay_color{255, 255, 255, 255};
  NormalMapSettings normal_map;
  StMapSettings st_map;
  SlopeBlurSettings slope_blur;
  TextureBlendSettings texture_blend;
  std::optional<Uuid> texture_source;
  std::optional<Uuid> fx_reference_source;
  std::optional<Uuid> st_map_source;
  // Focus Blur (DOF-R1): lens intent beside its depth Image (empty: Auto).
  FocusBlurSettings focus_blur;
  std::optional<Uuid> focus_blur_source;
  SurfaceMapSettings surface_map;
  SpectralRefractionSettings spectral_refraction{.lights = {}};
  std::optional<Uuid> surface_source, surface_reflection_source;
  LightWrapSettings light_wrap;
  std::optional<Uuid> light_wrap_source, light_wrap_point;
  ToneSettings tone; RefineMatteSettings refine_matte;
  std::optional<Uuid> tone_matte_source, tone_light_point, refine_matte_keep, refine_matte_remove;
  SpeedLinesSettings speed_lines;
  RainDropsSettings rain_drops;
  // Center Object moves the burst center; Guide Path drives Along Path.
  std::optional<Uuid> speed_lines_center, speed_lines_path;
  // Lens Flare: elements are seeded by effect defaults; Light Object drives Object mode;
  // Dirt Image is the lens-surface mask image when the dirt source is Image.
  // Occluders are the Mask objects that block the light (the Field layers are the
  // Field occluders).
  LensFlareSettings lens_flare;
  std::optional<Uuid> lens_flare_light;
  std::optional<Uuid> lens_flare_dirt_image;
  std::vector<LensFlareOccluder> lens_flare_occluders;
  FragmentShiftSettings fragment_shift;
  DatabendSettings databend;
  PixelSortSettings pixel_sort;
  BevelSettings bevel;
  ContourSettings contour;
  std::array<std::vector<SplineProfilePoint>,3> bevel_profiles;
  std::optional<Uuid> slice_source;
  ScalarNoiseSettings transition_noise;
  std::optional<Uuid> transition_shape_source, transition_luma_source;
  DitherSettings dither;
  PaletteSettings palette;
  double chromatic_aberration_distance{8.0};
  double chromatic_aberration_angle{};
  ChromaticAberrationChannels chromatic_aberration_channels{ChromaticAberrationChannels::red_green};
  BlendMode chromatic_aberration_first_blend{BlendMode::add};
  BlendMode chromatic_aberration_second_blend{BlendMode::add};
  bool chromatic_aberration_background_aware{};

  double spread_radius{};
  Point shadow_offset{8.0, 8.0};
  Color shadow_color{default_effect_shadow_color(EffectType::drop_shadow)};
  double shadow_opacity{0.6};
  EffectBlendMode blend_mode{EffectBlendMode::normal};
  // Inside a Pattern, whether this filter reads the tile as periodic (effect_wrap.hpp).
  EffectWrapEdges wrap_edges{EffectWrapEdges::both};

  // Color adjustments preserve alpha and can be faded nondestructively.
  double adjustment_mix{1.0};
  double hue_shift{};
  double saturation{};
  double luminance{};
  bool colorize{};
  double colorize_hue{};
  double colorize_saturation{0.5};
  double brightness{};
  double contrast{};
  double gamma{1.0};
  bool linear_light{};
  EffectLevelsSettings levels;
  EffectCurvesSettings curves;

  // Echo age is normalized over copy count or maximum world-space travel.
  MotionBlurMode motion_blur_mode{MotionBlurMode::object_motion};
  MotionBlurRendering motion_blur_rendering{MotionBlurRendering::physical_shutter};
  bool motion_blur_override{};
  double motion_blur_shutter{180.0};
  std::int32_t motion_blur_samples{16};
  double motion_blur_alignment{}; // -1 left, 0 center, +1 right
  EchoContent echo_content{EchoContent::fill_and_stroke};
  bool echo_distance_mode{};
  double echo_interval{1.0};
  std::int32_t echo_copies{8};
  double echo_spacing{20.0};
  double echo_max_distance{200.0};
  bool echo_on_top{};
  // Opacity [0,1], hue [-180,180] degrees, scale [0,2].
  std::array<std::vector<SplineProfilePoint>, 3> echo_profiles;

  std::string opaque_payload;
  friend bool operator==(const EffectEntry&, const EffectEntry&) = default;
};

// An FX Graph (for its Output node) or an entry inside a group that an FX Graph node can
// hold (a filter or Merge): its `mask` holds the settings of the node's Mask input
// (docs/features/fx-graph.md, section 14), so its mask.* fields apply.
[[nodiscard]] bool effect_has_mask_input(const EffectEntry&) noexcept;
// The Mask FX settings a Mask input has: all but Source stage, Target and Premultiplied
// content (the wire is the source, the node the target, and effect masks scale color).
[[nodiscard]] constexpr bool mask_input_field(std::string_view member) noexcept {
  return member != "stage" && member != "target" && member != "premultiplied";
}

// Transient component edits, never serialized as document state.
struct EffectLevelsProperties final {
  EffectColorChannel channel{EffectColorChannel::master};
  std::optional<double> input_black{}, input_white{}, gamma{}, output_black{}, output_white{};
  friend bool operator==(const EffectLevelsProperties&, const EffectLevelsProperties&) = default;
};

struct EffectCurvePointCoordinate final {
  Uuid point; // Point identity in the explicitly named source effect.
  bool input{}; // Input position; false edits Output value.
  friend bool operator==(const EffectCurvePointCoordinate&, const EffectCurvePointCoordinate&) = default;
};

struct EffectCurveProperties final {
  EffectColorChannel channel{EffectColorChannel::master};
  Uuid source_effect; // Explicit identity for ordinal mapping of surviving points.
  std::vector<SplineProfilePoint> points;
  bool reset_to_identity{}; // Independent of source/topology; preserves endpoint IDs.
  // Explicit numeric submission also applies when equal to the displayed source
  // value in a mixed selection. Companion fields retain ordinary diff semantics.
  std::optional<EffectCurvePointCoordinate> coordinate;
  friend bool operator==(const EffectCurveProperties&, const EffectCurveProperties&) = default;
};

struct EchoProfileProperties final {
  std::size_t channel{};
  Uuid source_effect;
  std::vector<SplineProfilePoint> points;
  bool replace_values{};
  friend bool operator==(const EchoProfileProperties&, const EchoProfileProperties&) = default;
};

[[nodiscard]] bool effect_descends_from(const std::vector<EffectEntry>& effects,
                                        const Uuid& effect, const Uuid& ancestor) noexcept;
[[nodiscard]] bool effect_inside_mask(const std::vector<EffectEntry>& effects, std::optional<Uuid> parent) noexcept;
inline bool mask_processing_effect(EffectType type) noexcept {
  return type != EffectType::echo && type != EffectType::motion_blur &&
      type != EffectType::temporal_shift && type != EffectType::datamosh && type != EffectType::organic_flow && type != EffectType::ink_bleed &&
      type != EffectType::reaction_diffusion && type != EffectType::lenia && type != EffectType::mask;
}

struct EffectProperties final {
  std::optional<FxBranchSource> branch_source{};
  std::optional<AutoGainPatch> auto_gain{};
  std::optional<AutoGainRemapProperties> auto_gain_remap{};
  std::optional<HsvCurvesPatch> hsv{};
  std::optional<HsvCurveEdit> hsv_curve{};
  std::optional<GradientMapPatch> gradient_map{};
  std::optional<LensBlurPatch> lens{};
  std::optional<std::optional<Uuid>> lens_source{};
  std::optional<MaskPatch> mask{};
  std::optional<std::optional<Uuid>> mask_source{}, mask_target{};
  std::optional<double> opacity{};
  std::optional<std::vector<FieldAssignment>> fields{};
#define PROJECTED_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) std::optional<TYPE> MEMBER{};
#include "projected_shadow_fields.inc"
#undef PROJECTED_FIELD
#define LIGHT_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH, APPLIES) std::optional<TYPE> MEMBER{};
#include "light_effect_fields.inc"
#undef LIGHT_FIELD
  std::optional<std::optional<Uuid>> group{};
  std::optional<std::string> group_name{};
  std::optional<EffectGroupInput> group_input{};
  std::optional<EffectGroupComposition> group_composition{};
  std::optional<double> group_opacity{}; std::optional<RepeatPatch> repeat{};
  std::optional<bool> effect_only{};
  std::optional<MotionBlurMode> motion_blur_mode{};
  std::optional<MotionBlurRendering> motion_blur_rendering{};
  std::optional<bool> motion_blur_override{};
  std::optional<double> motion_blur_shutter{};
  std::optional<std::int32_t> motion_blur_samples{};
  std::optional<double> motion_blur_alignment{};
  std::optional<EchoContent> echo_content{};
  std::optional<bool> echo_distance_mode{};
  std::optional<double> echo_interval{};
  std::optional<std::int32_t> echo_copies{};
  std::optional<double> echo_spacing{};
  std::optional<double> echo_max_distance{};
  std::optional<bool> echo_on_top{};
  std::optional<EchoProfileProperties> echo_profile{};
  std::optional<bool> enabled{};
  std::optional<double> blur_radius{};
  std::optional<BlendColorSpace> blur_color_space{};
  std::optional<bool> blur_protect_alpha{};
  std::optional<double> directional_distance{};
  std::optional<double> directional_angle{};
  std::optional<RadialBlurMode> radial_blur_mode{};
  std::optional<bool> radial_blur_sharp{};
  std::optional<double> radial_blur_distance{};
  std::optional<double> radial_blur_center_x{};
  std::optional<double> radial_blur_center_y{};
  std::optional<std::optional<Uuid>> path_blur_source{};
  std::optional<double> path_blur_distance{};
  std::optional<double> path_blur_radius{};
  std::optional<double> path_blur_strength{};
  std::optional<double> film_grain_amount{};
  std::optional<double> film_grain_size{};
  std::optional<double> film_grain_roughness{};
  std::optional<double> film_grain_softness{};
  std::optional<bool> film_grain_monochromatic{};
  std::optional<double> film_grain_color_amount{};
  std::optional<double> film_grain_shadows{};
  std::optional<double> film_grain_midtones{};
  std::optional<double> film_grain_highlights{};
  std::optional<std::int32_t> film_grain_seed{};
  std::optional<double> film_grain_evolution{};
  std::optional<FilmGrainMapping> film_grain_mapping{};
  std::optional<bool> film_grain_seamless{};
  std::optional<Point> noise_deform_amount{};
  std::optional<ScalarNoiseSettings> noise_deform_noise{};
  std::optional<ScalarNoiseSettings> texture_noise{};
  std::optional<bool> texture_colorize{};
  std::optional<ScalarNoiseProperties> texture_noise_settings{};
  std::optional<std::vector<GradientStop>> texture_stops{};
  std::optional<NoiseTextureStopProperties> texture_stop{};
  bool texture_stops_replace_values{};
  // Editor commands; arrangements and cleanup resolve to stable stop component edits.
  std::optional<GradientStopArrangement> ramp_arrangement{};
  std::optional<BlendColorSpace> ramp_interpolation{};
  std::optional<bool> ramp_longest_hue_route{};
  std::optional<SampledGradientIntent> ramp_sampling{};
  std::optional<std::uint16_t> ramp_sample_count{};
  std::optional<double> pixelate_size{};
  std::optional<std::uint32_t> switch_index{};
  std::optional<MorphologyPatch> morphology{};
  std::optional<NeighborhoodPatch> neighborhood{};
  std::optional<TransitionPatch> transition{};
  std::optional<SlicePatch> slice{};
  std::optional<KaleidoscopePatch> kaleidoscope{};
  std::optional<CoordinateSpacePatch> coordinate_space{};
  std::optional<RecursiveRepeatPatch> recursive_repeat{};
  std::optional<std::optional<Uuid>> coordinate_space_source{};
  std::optional<TemporalShiftPatch> temporal_shift{};
  std::optional<DatamoshPatch> datamosh{};
  std::optional<OrganicFlowPatch> organic_flow{};
  std::optional<ScalarNoiseSettings> organic_flow_noise{};
  std::optional<ScalarNoiseProperties> organic_flow_noise_settings{};
  std::optional<OrganicSourceRemapProperties> organic_source_remap{};
  std::optional<InkBleedPatch> ink_bleed{};
  std::optional<RasterTransformPatch> transform{};
  std::optional<MergePatch> merge{};
  std::optional<ObjectImagePatch> object_image{};
  std::optional<CombineChannelsPatch> combine_channels{};
  std::optional<std::optional<Uuid>> object_image_source{};
  std::optional<CornerPinPatch> corner_pin{};
  std::optional<LensDistortionPatch> lens_distortion{};
  std::optional<SwirlPatch> swirl{};
  std::optional<SwirlRemapProperties> swirl_remap{};
  std::optional<ChannelShufflePatch> channel_shuffle{};
  std::optional<PosterizePatch> posterize{};
  std::optional<ThresholdPatch> threshold{};
  std::optional<InvertColorsPatch> invert_colors{};
  std::optional<OcioEffectPatch> ocio{};
  std::optional<RoundCornersPatch> round_corners{};
  std::optional<StrokeFxPatch> stroke{};
  std::optional<DistancePatch> distance{};
  std::optional<DistanceFalloffProperties> distance_falloff{};
  std::optional<CurvatureFxPatch> curvature{};
  std::optional<AmbientOcclusionPatch> ambient_occlusion{};
  std::optional<FloodFillPatch> flood_fill{};
  std::optional<KuwaharaPatch> kuwahara{}; std::optional<SharpenPatch> sharpen{}; std::optional<VideoDenoisePatch> video_denoise{}; std::optional<SeamlessBlendPatch> seamless_blend{};
  std::optional<ReactionDiffusionPatch> reaction_diffusion{};
  std::optional<LeniaPatch> lenia{};
  std::optional<FlowBlurPatch> flow_blur{}; std::optional<CompressionCleanupPatch> compression_cleanup{}; std::optional<InkLinesPatch> ink_lines{};
  std::optional<DeflickerPatch> deflicker{};
  std::optional<NanCleanupPatch> nan_cleanup{};
  std::optional<FxBakerPatch> fx_baker{};
  std::optional<CrosshatchPatch> crosshatch{};
  std::optional<DisplayPatch> display{};
  std::optional<SdfBlendPatch> sdf_blend{};
  std::optional<VignettePatch> vignette{};
  std::optional<std::optional<Uuid>> vignette_source{};
  std::optional<ColorSimplifyPatch> color_simplify{};
  std::optional<RemoveSmallDetailsPatch> remove_small_details{};
  std::optional<EdgeSmoothingPatch> edge_smoothing{};
  std::optional<MosaicPatch> mosaic{};
  std::optional<HalftoneFxPatch> halftone{};
  // Replaces the whole Shape Set list.
  std::optional<std::vector<Uuid>> halftone_shapes{};
  std::optional<ColorReplacePatch> color_replace{};
  std::optional<DeltaKeyerPatch> delta_keyer{};
  std::optional<std::optional<Uuid>> keyer_clean_plate{}, keyer_solid_source{}, keyer_garbage_source{};
  std::optional<TemperatureTintPatch> temperature_tint{};
  std::optional<ShadowsHighlightsPatch> shadows_highlights{};
  std::optional<Color> unmultiply_color{};
  std::optional<Color> overlay_color{};
  std::optional<NormalMapPatch> normal_map{};
  std::optional<StMapPatch> st_map{};
  std::optional<SlopeBlurPatch> slope_blur{};
  std::optional<TextureBlendPatch> texture_blend{};
  std::optional<std::optional<Uuid>> texture_source{};
  std::optional<std::optional<Uuid>> fx_reference_source{};
  std::optional<std::optional<Uuid>> st_map_source{};
  std::optional<FocusBlurPatch> focus_blur{};
  std::optional<std::optional<Uuid>> focus_blur_source{};
  std::optional<SurfaceMapPatch> surface_map{};
  std::optional<SpectralRefractionPatch> spectral_refraction{};
  std::optional<std::optional<Uuid>> surface_source{}, surface_reflection_source{};
  std::optional<SurfaceResponseProperties> surface_response{};
  std::optional<LightWrapPatch> light_wrap{};
  std::optional<std::optional<Uuid>> light_wrap_source{}, light_wrap_point{};
  std::optional<LightWrapFalloffProperties> light_wrap_falloff{};
  std::optional<MorphologyProfileProperties> morphology_profile{};
  std::optional<TonePatch> tone{}; std::optional<RefineMattePatch> refine_matte{};
  std::optional<std::optional<Uuid>> tone_matte_source{}, tone_light_point{}, refine_matte_keep{}, refine_matte_remove{};
  std::optional<SpeedLinesPatch> speed_lines{};
  std::optional<RainDropsPatch> rain_drops{};
  std::optional<std::optional<Uuid>> speed_lines_center{}, speed_lines_path{};
  std::optional<LensFlarePatch> lens_flare{};
  std::optional<std::optional<Uuid>> lens_flare_light{};
  std::optional<std::optional<Uuid>> lens_flare_dirt_image{};
  std::optional<LensFlareElementPatch> lens_flare_element{};
  std::optional<LensFlareElementsEdit> lens_flare_elements{};
  std::optional<LensFlareGroupPatch> lens_flare_group{};
  std::optional<LensFlareOccludersEdit> lens_flare_occluders{};
  std::optional<LensFlareOccluderPatch> lens_flare_occluder{};
  std::optional<FragmentShiftPatch> fragment_shift{};
  std::optional<DatabendPatch> databend{};
  std::optional<PixelSortPatch> pixel_sort{};
  std::optional<BevelPatch> bevel{};
  std::optional<ContourPatch> contour{};
  std::optional<ContourRemapProperties> contour_remap{};
  std::optional<std::vector<GradientStop>> contour_stops{};
  std::optional<NoiseTextureStopProperties> contour_stop{};
  bool contour_stops_replace_values{};
  std::optional<BevelProfileProperties> bevel_profile{};
  std::optional<std::optional<Uuid>> slice_source{};
  std::optional<ScalarNoiseSettings> transition_noise{};
  std::optional<ScalarNoiseProperties> transition_noise_settings{};
  std::optional<std::optional<Uuid>> transition_shape_source{}, transition_luma_source{};
  std::optional<DitherPatch> dither{};
  std::optional<PalettePatch> palette{};
  std::optional<double> chromatic_aberration_distance{};
  std::optional<double> chromatic_aberration_angle{};
  std::optional<ChromaticAberrationChannels> chromatic_aberration_channels{};
  std::optional<BlendMode> chromatic_aberration_first_blend{};
  std::optional<BlendMode> chromatic_aberration_second_blend{};
  std::optional<bool> chromatic_aberration_background_aware{};
  std::optional<double> spread_radius{};
  std::optional<Point> shadow_offset{};
  std::optional<Color> shadow_color{};
  std::optional<double> shadow_opacity{};
  std::optional<EffectBlendMode> blend_mode{};
  std::optional<EffectWrapEdges> wrap_edges{};
  std::optional<double> adjustment_mix{};
  std::optional<double> hue_shift{};
  std::optional<double> saturation{};
  std::optional<double> luminance{};
  std::optional<bool> colorize{};
  std::optional<double> colorize_hue{};
  std::optional<double> colorize_saturation{};
  std::optional<double> brightness{};
  std::optional<double> contrast{};
  std::optional<double> gamma{};
  std::optional<bool> linear_light{};
  std::optional<EffectLevelsSettings> levels{};
  std::optional<EffectCurvesSettings> curves{};
  std::optional<double> shadow_offset_x{}, shadow_offset_y{};
  std::optional<double> noise_deform_amount_x{}, noise_deform_amount_y{};
  std::optional<ScalarNoiseProperties> noise_deform_settings{};
  std::optional<EffectLevelsProperties> levels_channel{};
  std::optional<EffectCurveProperties> curve_channel{};
  // Transient owner-local identity reset; cannot accompany curves/curve_channel.
  bool reset_all_curves{};
  [[nodiscard]] bool has_components() const noexcept;
  friend bool operator==(const EffectProperties&, const EffectProperties&) = default;
};

struct EffectSelection final {
  Uuid definition;
  Uuid effect;
  friend bool operator==(const EffectSelection&, const EffectSelection&) = default;
};

struct StyleDefinitionIntent final {
  Uuid id;
  std::string name{"Style"};
  std::vector<AppearanceEntry> entries;
  std::vector<EffectEntry> effects;
  std::optional<AudioFxChain> audio_fx{};
  friend bool operator==(const StyleDefinitionIntent&,
                         const StyleDefinitionIntent&) = default;
};

struct StyleTagIntent final {
  Uuid id;
  Uuid owner;
  Uuid definition;
  bool enabled{true};
  friend bool operator==(const StyleTagIntent&, const StyleTagIntent&) = default;
};

struct ObjectAppearanceIntent final {
  Uuid owner;
  std::vector<AppearanceEntry> base_entries;
  std::vector<Uuid> style_tags;
  friend bool operator==(const ObjectAppearanceIntent&,
                         const ObjectAppearanceIntent&) = default;
};

}  // namespace vecto::core
