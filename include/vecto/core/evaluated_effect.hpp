#pragma once

#include "vecto/core/appearance.hpp"
#include "vecto/core/datamosh_sweep.hpp"
#include "vecto/core/fx_bake.hpp"
#include "vecto/core/video_provenance.hpp"
#include "vecto/core/evaluated_slice.hpp"
#include "vecto/core/evaluated_coordinate_space.hpp"
#include "vecto/core/evaluated_color_range.hpp"
#include "vecto/core/evaluated_growth.hpp"
#include "vecto/core/evaluated_object_field.hpp"
#include "vecto/core/evaluated_optical_flow.hpp"
#include "vecto/core/evaluated_curvature.hpp"
#include "vecto/core/evaluated_lens_flare.hpp"
#include "vecto/core/evaluated_noise_field.hpp"
#include "vecto/core/evaluated_field_pass.hpp"
#include "vecto/core/evaluated_fx_graph.hpp"
#include "vecto/core/evaluated_pattern.hpp"
#include "vecto/geometry/rain_drops_simulation.hpp"
#include "vecto/geometry/speed_lines_layout.hpp"
#include "vecto/geometry/halftone_glyphs.hpp"
#include "vecto/core/geometry_evaluation_context.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
struct GraphField;

// Disposable guide geometry resolved from authoritative Path Blur source intent.
struct EvaluatedPathBlurSegment final {
  Point from;
  Point to;
  Point tangent_from;
  Point tangent_to;
  friend bool operator==(const EvaluatedPathBlurSegment&,
                         const EvaluatedPathBlurSegment&) = default;
};

struct DrawItem;
struct EvaluatedScene;
struct ImagePixels;
struct EvaluatedDatamoshSource;
struct EvaluatedEchoSample final {
  std::shared_ptr<const DrawItem> item;
  AffineTransform to_owner;
  Rect owner_bounds;
  double opacity{1.0};
  double hue{};
  friend bool operator==(const EvaluatedEchoSample&, const EvaluatedEchoSample&) = default;
};

// Motion Blur, Object + deformation (FX-012): one picture the shutter saw. The effect's taps
// name it by their `item`; a tap without one replays the current input, and a tap's
// `opacity` is its weight in its exposure.
struct EvaluatedMotionBlurSnapshot final {
  // Evaluated picture before this FX stage at the snapshot time.
  std::shared_ptr<const DrawItem> item;
  // Bounds of that picture in the space it is drawn in (owner-local; canvas for FX layers).
  Rect picture_bounds;
  friend bool operator==(const EvaluatedMotionBlurSnapshot&,
                         const EvaluatedMotionBlurSnapshot&) = default;
};

struct EvaluatedTemporalSample final {
  double frame{};
  EvaluatedEchoSample source;
  friend bool operator==(const EvaluatedTemporalSample&, const EvaluatedTemporalSample&) = default;
};

struct EvaluatedTemporalTransform final {
  double frame{};
  AffineTransform to_owner;
  Point geometry_size{1,1};
  Rect geometry_bounds{};
  friend bool operator==(const EvaluatedTemporalTransform&, const EvaluatedTemporalTransform&) = default;
};

// Corresponding evaluated cubics, never authored path data. A frame shares its
// geometry between interpolation intervals. Coverage is independent of paint.
using TemporalCubics = std::vector<std::array<Point,4>>;
struct EvaluatedTemporalGeometry final {
  std::shared_ptr<const DrawItem> input; // Immutable pre-FX appearance and mapping.
  std::vector<std::shared_ptr<const TemporalCubics>> frames;
  std::vector<Rect> segment_bounds; // Current owner-local swept control hulls.
};

// Disposable per-frame Speed Lines layout in the FX owner's coordinates (world
// for Filter Layers), compared by content so unchanged holds reuse caches.
// The simulated water at this frame. Frames are immutable and shared by identity.
struct EvaluatedRainDrops final {
  std::shared_ptr<const ::vecto::geometry::RainDropsFrame> frame;
  friend bool operator==(const EvaluatedRainDrops&, const EvaluatedRainDrops&) = default;
};
struct EvaluatedSpeedLines final {
  std::shared_ptr<const ::vecto::geometry::SpeedLinesGeometry> geometry;
  Rect frame; // The filled frame (Artboard or owner bounds), possibly beyond the input.
  friend bool operator==(const EvaluatedSpeedLines& a, const EvaluatedSpeedLines& b) {
    return a.frame == b.frame && (a.geometry == b.geometry || (a.geometry && b.geometry && *a.geometry == *b.geometry));
  }
};
// Lens Flare draw data shared between frames, compared by content.
// Halftone glyph set (Characters or Shape Set) in unit cell space, compared by content.
struct EvaluatedHalftoneGlyphs final {
  std::shared_ptr<const ::vecto::geometry::HalftoneGlyphSet> set;
  friend bool operator==(const EvaluatedHalftoneGlyphs& a, const EvaluatedHalftoneGlyphs& b) {
    return a.set == b.set || (a.set && b.set && *a.set == *b.set);
  }
};
struct EvaluatedLensFlareRender final {
  std::shared_ptr<const EvaluatedLensFlare> data;
  friend bool operator==(const EvaluatedLensFlareRender& a, const EvaluatedLensFlareRender& b) {
    return a.data == b.data || (a.data && b.data && *a.data == *b.data);
  }
};
struct EvaluatedEffect final {
#define LIGHT_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH, APPLIES) TYPE MEMBER{DEFAULT};
#include "light_effect_fields.inc"
#undef LIGHT_FIELD
  MaskSettings mask;
  std::optional<Uuid> mask_source, mask_target;
  std::shared_ptr<const EvaluatedScene> mask_scene;
  // A Cryptomatte Mask's picked names (MaskObjectIntent::mattes).
  std::vector<std::string> mask_mattes;
  // Mask mode ID Colors of a Cryptomatte Mask: its layer images in their ID colors.
  std::shared_ptr<const EvaluatedScene> mask_display_scene;
  // World offset of the source coverage (a following Mask object's offset).
  AffineTransform mask_offset{};
  bool mask_preview{}; // transient inspection only
  MaskDisplay mask_display{MaskDisplay::none};  // Mask mode coverage display (session state)
  bool mask_display_combined{};  // display the target's whole Mask stack, not this Mask alone
  double opacity{1.0};
  struct ParameterMap final {
    std::string property;
    Rect bounds; // FX raster's owner-local coordinates; world for Filter Layers.
    std::uint32_t width{}, height{};
    double minimum{}, maximum{}, support{};
    std::shared_ptr<const std::vector<float>> pixels; // normalized scalar, CPU -> GPU only
    double support_minimum{}, support_maximum{}; // Conservative signed range, including Mask neutral.
    std::shared_ptr<const EvaluatedColorRangeParameter> color_range{}; // GPU-resident image Mask program.
    std::shared_ptr<const EvaluatedObjectFieldParameter> object_field{}; // GPU-resident Object Field.
    std::shared_ptr<const EvaluatedOpticalFlowParameter> optical_flow{}; // GPU-resident Optical Flow Field.
    std::shared_ptr<const EvaluatedCurvatureParameter> curvature{}; // Per-pixel GPU AO rays.
    std::shared_ptr<const EvaluatedGrowthParameter> growth{}; // Retained GPU arrival map.
    std::shared_ptr<const EvaluatedNoiseFieldParameter> noise{}; // Per-pixel GPU Noise Field.
    // A Field stack reading Repeat Iteration inside a repeating FX Group: this pass of it.
    std::shared_ptr<const EvaluatedFieldPassProgram> pass_program{};
    std::uint32_t pass{};
    friend bool operator==(const ParameterMap& a, const ParameterMap& b) {
      return a.property == b.property && a.bounds == b.bounds && a.width == b.width &&
          a.height == b.height && a.minimum == b.minimum && a.maximum == b.maximum &&
          a.support == b.support && a.support_minimum == b.support_minimum && a.support_maximum == b.support_maximum &&
          (a.pixels == b.pixels || (a.pixels && b.pixels && *a.pixels == *b.pixels)) &&
          (a.color_range == b.color_range || (a.color_range && b.color_range && *a.color_range == *b.color_range)) &&
          (a.object_field == b.object_field || (a.object_field && b.object_field && *a.object_field == *b.object_field)) &&
          (a.optical_flow == b.optical_flow || (a.optical_flow && b.optical_flow && *a.optical_flow == *b.optical_flow)) &&
          (a.curvature == b.curvature || (a.curvature && b.curvature && *a.curvature == *b.curvature)) &&
          (a.growth == b.growth || (a.growth && b.growth && *a.growth == *b.growth)) &&
          (a.noise == b.noise || (a.noise && b.noise && *a.noise == *b.noise)) &&
          a.pass == b.pass && (a.pass_program == b.pass_program ||
              (a.pass_program && b.pass_program && *a.pass_program == *b.pass_program));
    }
  };
  std::vector<ParameterMap> parameter_maps;
  // Per-pass data of an effect inside a repeating FX Group, keyed by FxPass::path
  // (fx_repeat.hpp). Outside loops the ordinary members above apply.
  struct PassSlot final {
    std::uint64_t path{};
    Rect source, output, reference; // the incoming/outgoing stage domains of this pass
    EvaluatedCoordinateSpace coordinate_mesh;
    std::vector<ParameterMap> parameter_maps;
    bool has_parameter_maps{};
    // The FX's settings in this pass when values driven by a Repeat zone's Iteration change
    // them (docs/features/fx-graph.md, section 17); null when the pass uses the shared ones.
    std::shared_ptr<const EffectEntry> settings;
    friend bool operator==(const PassSlot& a, const PassSlot& b) {
      return a.path == b.path && a.source == b.source && a.output == b.output && a.reference == b.reference &&
             a.coordinate_mesh == b.coordinate_mesh && a.parameter_maps == b.parameter_maps &&
             a.has_parameter_maps == b.has_parameter_maps &&
             (a.settings == b.settings || (a.settings && b.settings && *a.settings == *b.settings));
    }
  };
  // Shared so that per-pass views copy a pointer, compared by value for caching.
  struct PassSlots final {
    std::shared_ptr<std::vector<PassSlot>> entries;
    [[nodiscard]] bool empty() const noexcept { return !entries || entries->empty(); }
    friend bool operator==(const PassSlots& a, const PassSlots& b) {
      return a.entries == b.entries || (a.empty() && b.empty()) || (a.entries && b.entries && *a.entries == *b.entries);
    }
  };
  PassSlots pass_slots;
  struct DatamoshFrame final {
    EvaluatedTemporalSample source; // Source mapping and bounds are world-space.
    DatamoshSettings settings;
    OrganicFlowSettings organic_flow;
    InkBleedSettings ink_bleed;
    ReactionDiffusionSettings reaction_diffusion;
    LeniaSettings lenia;
    AffineTransform organic_world; // Owner world for Organic Flow and Ink Bleed.
    Rect organic_source_bounds;
    std::vector<ParameterMap> parameter_maps; // World-space, sampled at this step's time.
    bool enabled{true};
    friend bool operator==(const DatamoshFrame&, const DatamoshFrame&) = default;
  };
  DatamoshSettings datamosh;
  OrganicFlowSettings organic_flow;
  InkBleedSettings ink_bleed;
  ReactionDiffusionSettings reaction_diffusion;
  LeniaSettings lenia;
  std::shared_ptr<const EvaluatedDatamoshSource> datamosh_source;
  AffineTransform datamosh_world;
  // Ink Bleed: world motion from every earlier replay frame to this one (DatamoshSweep).
  std::shared_ptr<const std::vector<AffineTransform>> datamosh_path;
  TemporalShiftSettings temporal_shift;
  std::vector<EvaluatedTemporalSample> temporal_samples;
  std::vector<EvaluatedTemporalTransform> temporal_motion;
  std::shared_ptr<const EvaluatedTemporalGeometry> temporal_geometry;
  Rect temporal_motion_bounds;
  std::shared_ptr<const std::uint8_t> temporal_identity;
  double temporal_frame{}, temporal_fps{30}, temporal_start{}, temporal_end{};
  bool temporal_ready{}; // An empty, ready result is transparent, not a bypass.
  NeighborhoodSettings neighborhood;
  TransitionSettings transition;
  bool branch_uncomposited{};
  bool branch_output{}; // Disposable capture endpoint, never authored state.
  std::shared_ptr<const EvaluatedScene> transition_scene;
  SliceSettings slice;
  KaleidoscopeSettings kaleidoscope;
  CoordinateSpaceSettings coordinate_space;
  RecursiveRepeatSettings recursive_repeat;
  std::optional<Uuid> coordinate_space_source;
  EvaluatedCoordinateSpace coordinate_mesh;
  RasterTransformSettings transform;
  MergeSettings merge;
  // Object graph image sources (procedural-materials.md 4.1). `image_source_scene` is what
  // Rasterize or Object Image draws, `image_source_to_owner` maps its coordinates into the
  // owner's local space and `image_source_bounds` is its owner-local extent. Rasterize's scene
  // is built from the geometry wired into it, Object Image's from its source object.
  ObjectImageSettings object_image;
  std::optional<Uuid> object_image_source;
  CombineChannelsSettings combine_channels;
  std::shared_ptr<const EvaluatedScene> image_source_scene;
  AffineTransform image_source_to_owner;
  Rect image_source_bounds;
  // An object graph FX node's Field sockets (procedural-materials.md, MAT-012): each wired
  // parameter with the Field the graph evaluated for it. Its Field layers name these sources.
  std::vector<std::pair<std::string, std::shared_ptr<const GraphField>>> graph_fields;
  CornerPinSettings corner_pin;
  LensDistortionSettings lens_distortion;
  SwirlSettings swirl;
  Rect swirl_source_bounds;
  Rect lens_reference_bounds; // Original artwork in FX-owner space, independent of upstream padding.
  Rect lens_source_bounds; // Finite incoming raster stage for edge sampling.
  Rect lens_output_bounds;
  Rect corner_pin_source_bounds;
  Rect transform_source_bounds; // Owner-local incoming stage, before surface padding.
  Rect transform_output_bounds; // Finite domain for nontransparent edge sampling.
  ChannelShuffleSettings channel_shuffle;
  PosterizeSettings posterize;
  ThresholdSettings threshold;
  InvertColorsSettings invert_colors;
  OcioEffectSettings ocio;
  KuwaharaSettings kuwahara;
  SharpenSettings sharpen;
  RoundCornersSettings round_corners;
  StrokeFxSettings stroke;
  DistanceSettings distance;
  CurvatureFxSettings curvature;
  AmbientOcclusionSettings ambient_occlusion;
  FloodFillSettings flood_fill;
  // Stroke Pattern fill: the referenced Pattern's evaluated tile, bound after scopes.
  std::shared_ptr<const EvaluatedPatternTile> stroke_pattern;
  VideoDenoiseSettings video_denoise;
  bool denoise_upstream_temporal{}, denoise_limited{}, denoise_pending{}, denoise_boundary{};
  std::shared_ptr<const VideoProvenance> denoise_input;
  std::shared_ptr<const DrawItem> denoise_source;
  FlowBlurSettings flow_blur;
  CompressionCleanupSettings compression_cleanup;
  InkLinesSettings ink_lines;
  DeflickerSettings deflicker;
  NanCleanupSettings nan_cleanup;
  FxBakerSettings fx_baker;
  // FX Baker with a stored frame valid for this frame: the renderer draws it at the
  // Baker's position. Upstream entries it replaces carry baked_bypass and do no work.
  std::optional<FxBakeHandle> baked;
  bool baked_bypass{};
  CrosshatchSettings crosshatch;
  DisplaySettings display;
  AffineTransform display_to_world;
  double display_seconds{};
  std::shared_ptr<const OpticalFlowGrid> crosshatch_motion;
  Rect crosshatch_image_bounds;
  SeamlessBlendSettings seamless_blend;
  SdfBlendSettings sdf_blend;
  VignetteSettings vignette;
  std::optional<Uuid> vignette_source;
  std::shared_ptr<const CanonicalPath> vignette_contour;
  ColorSimplifySettings color_simplify;
  RemoveSmallDetailsSettings remove_small_details;
  EdgeSmoothingSettings edge_smoothing;
  MosaicSettings mosaic;
  HalftoneFxSettings halftone;
  std::vector<Uuid> halftone_shapes;
  EvaluatedHalftoneGlyphs halftone_glyphs;  // bind_halftone_effects; empty for built-in marks.
  // Seconds at this frame while glyphs cycle; zero otherwise, so still screens keep their cache.
  double halftone_seconds{};
  ColorReplaceSettings color_replace;
  DeltaKeyerSettings delta_keyer;
  std::optional<Uuid> keyer_clean_plate, keyer_solid_source, keyer_garbage_source;
  std::shared_ptr<const EvaluatedScene> keyer_plate_scene, keyer_solid_scene, keyer_garbage_scene;
  TemperatureTintSettings temperature_tint;
  ShadowsHighlightsSettings shadows_highlights;
  AutoGainSettings auto_gain;
  std::vector<ParameterMap> auto_gain_reference_maps;
  Color unmultiply_color{0, 0, 0, 255};
  Color overlay_color{255, 255, 255, 255};
  NormalMapSettings normal_map;
  StMapSettings st_map;
  SlopeBlurSettings slope_blur;
  TextureBlendSettings texture_blend;
  std::optional<Uuid> texture_source;
  std::optional<Uuid> fx_reference_source;
  std::shared_ptr<const EvaluatedScene> fx_reference_scene;
  Rect fx_reference_bounds; // Source output in the receiving owner coordinate space.
  std::optional<Uuid> st_map_source;
  std::shared_ptr<const EvaluatedScene> st_map_scene;
  Rect st_map_source_bounds;
  Point st_map_origin{};
  std::shared_ptr<const EvaluatedScene> texture_scene;
  Rect texture_source_bounds;
  FocusBlurSettings focus_blur;
  std::optional<Uuid> focus_blur_source;  // Authored; empty is Auto.
  // The resolved depth Image (explicit or Auto), captured for pixel-aligned drawing.
  std::shared_ptr<const EvaluatedScene> focus_blur_depth_scene;
  // The scene is a Depth (AI) frame: lower resolution than the picture, so it is scaled up to it.
  bool focus_blur_depth_ai{};
  Rect focus_blur_depth_bounds;  // Depth image extent in the receiving owner's coordinates.
  SurfaceMapSettings surface_map;
  SpectralRefractionSettings spectral_refraction{.lights = {}};
  std::optional<Uuid> surface_source, surface_reflection_source;
  std::shared_ptr<const EvaluatedScene> surface_scene, surface_reflection_scene;
  Point surface_origin{}, surface_reflection_origin{};
  LightWrapSettings light_wrap;
  std::optional<Uuid> light_wrap_source, light_wrap_point;
  std::shared_ptr<const EvaluatedScene> light_wrap_scene; // World-anchored light source capture.
  std::optional<Point> light_wrap_point_local;             // Toward Point target in owner-local units.
  ToneSettings tone;
  std::optional<Uuid> tone_matte_source, tone_light_point;
  std::shared_ptr<const EvaluatedScene> tone_matte_scene;  // World-anchored drawn matte (Fields use tone.matte maps).
  std::optional<Point> tone_light_point_local;
  RefineMatteSettings refine_matte;
  std::optional<Uuid> refine_matte_keep, refine_matte_remove;
  // World-anchored drawn hints; Field hints use refine_matte.keep/remove maps.
  std::shared_ptr<const EvaluatedScene> refine_matte_keep_scene, refine_matte_remove_scene;
  SpeedLinesSettings speed_lines;
  std::optional<Uuid> speed_lines_center, speed_lines_path;
  EvaluatedSpeedLines speed_lines_geometry;
  RainDropsSettings rain_drops;
  EvaluatedRainDrops rain_drops_water;
  LensFlareSettings lens_flare;
  std::optional<Uuid> lens_flare_light, lens_flare_dirt_image;
  std::vector<LensFlareOccluder> lens_flare_occluders;
  // Resolved draw data (bind_lens_flare_effects); compared by value for caching.
  EvaluatedLensFlareRender lens_flare_render;
  // World-anchored captures of the Mask-object occluders that reach the light's
  // disc (bind_mask_sources); empty when nothing can block the light.
  std::vector<std::shared_ptr<const EvaluatedScene>> lens_flare_occluder_scenes;
  // A live Dirt Image source: an earlier top-level stage of this FX stack, whose output
  // the renderer reuses in the same pass, or else a world-anchored capture
  // (bind_mask_sources) and the rectangle of it that covers the lens frame.
  std::optional<Uuid> lens_flare_dirt_stage;
  std::shared_ptr<const EvaluatedScene> lens_flare_dirt_scene;
  Rect lens_flare_dirt_rect;
  FragmentShiftSettings fragment_shift;
  DatabendSettings databend;
  Rect databend_source_bounds;
  PixelSortSettings pixel_sort;
  Rect pixel_sort_source_bounds;
  Rect fragment_shift_source_bounds; // Incoming owner-local stage, before surface padding.
  Rect channel_shuffle_source_bounds; // Finite incoming stage domain, before raster padding.
  Rect invert_colors_source_bounds; // Alpha inversion excludes transparent allocation padding.
  BevelSettings bevel;
  ContourSettings contour;
  std::array<std::vector<SplineProfilePoint>,3> bevel_profiles;
  std::optional<Uuid> slice_source;
  EvaluatedSlices slices;
  ScalarNoiseSettings transition_noise;
  std::optional<Uuid> transition_shape_source, transition_luma_source;
  // Disposable normalized control-shape geometry, independent of renderer types.
  struct TransitionSegment final {
    Point from, to;
    bool closed{};
    friend bool operator==(const TransitionSegment&, const TransitionSegment&) = default;
  };
  std::vector<TransitionSegment> transition_segments;
  bool transition_even_odd{};
  std::shared_ptr<const ImagePixels> transition_image;
  DitherSettings dither;
  PaletteSettings palette;
  bool palette_available{false};
  bool palette_source_only{false};
  double dither_frame{0};
  // World-space filter-layer rasters need the input occurrence's layer basis.
  std::optional<AffineTransform> dither_layer_mapping;
  // Filter-layer surfaces are canvas-space; ordinary effects are owner-local.
  std::optional<AffineTransform> noise_object_mapping;
#define PROJECTED_FIELD(TYPE, MEMBER, DEFAULT, LOW, HIGH) TYPE MEMBER{DEFAULT};
#include "projected_shadow_fields.inc"
#undef PROJECTED_FIELD
  // Disposable owner-local bounds of this stage's input, including preceding FX.
  Rect projected_source_bounds;
  MotionBlurMode motion_blur_mode{MotionBlurMode::object_motion};
  MotionBlurRendering motion_blur_rendering{MotionBlurRendering::physical_shutter};
  bool motion_blur_override{};
  double motion_blur_shutter{180.0};
  std::int32_t motion_blur_samples{16};
  double motion_blur_alignment{};
  EchoContent echo_content{EchoContent::fill_and_stroke};
  bool echo_distance_mode{};
  double echo_interval{1.0};
  std::int32_t echo_copies{8};
  double echo_spacing{20.0};
  double echo_max_distance{200.0};
  bool echo_on_top{};
  std::array<std::vector<SplineProfilePoint>, 3> echo_profiles;
  std::vector<EvaluatedEchoSample> echo_samples;
  // Anchored stack, nearest to farthest. Samples sets the total copy count;
  // the final/farthest exposure is in echo_samples.
  std::vector<std::vector<EvaluatedEchoSample>> motion_blur_layers;
  // Object + deformation: every picture the taps replay, in time order. Empty in Object motion.
  std::vector<EvaluatedMotionBlurSnapshot> motion_blur_snapshots;
  Uuid effect;
  std::optional<Uuid> group;
  EffectGroupInput group_input{EffectGroupInput::parent_input};
  EffectGroupComposition group_composition{EffectGroupComposition::composite_branch};
  double group_opacity{1.0};
  RepeatIntent repeat{.iterations = 1, .output = RepeatOutput::last};
  // An FX Graph's compiled schedule (evaluated_fx_graph.hpp); null on every other kind.
  std::shared_ptr<const EvaluatedFxGraph> fx_graph;
  // On a frame-history FX Graph member: the part of its graph that produces its image input
  // (fx_graph_input_schedule). Copies of the object at other frames end there.
  std::shared_ptr<const EvaluatedFxGraph> fx_graph_input;
  // On an FX Graph member: bit i is set while side input i (fx_graph_side_inputs) is wired,
  // so the wired image replaces that picker's source, which is then not captured.
  std::uint32_t fx_graph_side_inputs{};
  // On an object graph's Combine Channels member: bit i is set while image input i holds a
  // Data image (procedural-materials.md 14), which it reads as one number.
  std::uint32_t fx_graph_data_inputs{};
  bool effect_only{};
  Uuid tag;
  Uuid definition;
  EffectType type{EffectType::gaussian_blur};
  bool enabled{true};
  double blur_radius{};
  LensBlurSettings lens;
  std::optional<Uuid> lens_source;
  std::shared_ptr<const EvaluatedScene> lens_scene;
  Point lens_origin{};
  BlendColorSpace blur_color_space{BlendColorSpace::linear_srgb};
  bool blur_protect_alpha{};
  double directional_distance{};
  double directional_angle{};
  RadialBlurMode radial_blur_mode{RadialBlurMode::spin};
  bool radial_blur_sharp{};
  double radial_blur_distance{};
  double radial_blur_center_x{};
  double radial_blur_center_y{};
  std::optional<Uuid> path_blur_source;
  double path_blur_distance{};
  double path_blur_radius{};
  double path_blur_strength{};
  std::uint8_t path_blur_tap_radius_limit{128};
  std::vector<EvaluatedPathBlurSegment> path_blur_segments;
  double film_grain_amount{};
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
  bool film_grain_seamless{true};
  // Disposable raster-space -> affected-object-local mapping for FX scopes.
  // Ordinary object effects already rasterize in local space and leave this unset.
  std::optional<AffineTransform> film_grain_object_mapping;
  Point noise_deform_amount{12.0, 12.0};
  ScalarNoiseSettings noise_deform_noise;
  NoiseTextureSettings noise_texture;
  BlendColorSpace ramp_interpolation{BlendColorSpace::oklch};
  bool ramp_longest_hue_route{};
  GradientMapSettings gradient_map;
  double pixelate_size{12.0};
  std::uint32_t switch_index{};
  MorphologySettings morphology;
  double chromatic_aberration_distance{8.0};
  double chromatic_aberration_angle{};
  ChromaticAberrationChannels chromatic_aberration_channels{ChromaticAberrationChannels::red_green};
  BlendMode chromatic_aberration_first_blend{BlendMode::add};
  BlendMode chromatic_aberration_second_blend{BlendMode::add};
  bool chromatic_aberration_background_aware{};
  double spread_radius{};
  Point shadow_offset{};
  AffineTransform shadow_offset_basis{}; // Authored offset space -> owner-local vector.
  Color shadow_color{};
  double shadow_opacity{};
  EffectBlendMode blend_mode{EffectBlendMode::normal};
  EffectWrapEdges wrap_edges{EffectWrapEdges::both};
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
  HsvCurvesSettings hsv;
  bool hsv_preview{}; // transient affected-range inspection
  std::optional<std::string> warning;
  friend bool operator==(const EvaluatedEffect&, const EvaluatedEffect&) = default;
};

// Includes Value-mode Opacity Fields that can raise a zero authored base.
[[nodiscard]] bool has_effect_opacity(const EvaluatedEffect&) noexcept;

// Immutable replay recipe, not playback-order history. A cursor evaluates only
// requested native source frames; the renderer retains bounded GPU checkpoints.
// Serialized intent is shared by all streams from one document revision and
// counted once by playback storage. No sequence of captured scenes is retained.
struct EvaluatedDatamoshSource final {
  using Sample = std::function<std::optional<EvaluatedEffect::DatamoshFrame>(double)>;
  double start_frame{}, end_frame{};
  double raster_scale{1};
  double fps{30};
  EvaluationQuality source_quality{EvaluationQuality::preview}; // fixed: never the presenter's tier
  std::shared_ptr<const std::string> snapshot;
  std::function<Sample()> open;
  std::shared_ptr<DatamoshSweep> sweep; // Ink Bleed: its source owners' keyed path.
};

}  // namespace vecto::core
