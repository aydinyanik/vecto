#pragma once
#include "vecto/core/artboard_audio.hpp"
#include "vecto/core/automata_intent.hpp"
#include "vecto/core/particle_intent.hpp"
#include "vecto/core/artboard_seamless.hpp"
#include "vecto/core/artboard_settings.hpp"
#include "vecto/core/render_settings.hpp"
#include "vecto/core/trim_intent.hpp"
#include "vecto/core/cross_cut_intent.hpp"
#include "vecto/core/grid_split_intent.hpp"
#include "vecto/core/edge_highlight_intent.hpp"
#include "vecto/core/spirograph_intent.hpp"
#include "vecto/core/wave_shape_intent.hpp"
#include "vecto/core/specialized_deformer_intents.hpp"
#include "vecto/core/slice_extend_intent.hpp"
#include "vecto/core/rig_binding_intent.hpp"
#include "vecto/core/packing_intent.hpp"
#include "vecto/core/halftone_intent.hpp"
#include "vecto/core/bezier_handles_intent.hpp"
#include "vecto/core/speed_lines.hpp"
#include "vecto/core/image_trace_intent.hpp"
#include "vecto/core/maze_intent.hpp"
#include "vecto/core/trail_intent.hpp"
#include "vecto/core/circle_packing_intent.hpp"
#include "vecto/core/puzzle_intent.hpp"
#include "vecto/core/growth_intent.hpp"
#include "vecto/core/repeat_intent.hpp"
#include "vecto/core/transform_modifier_intent.hpp"
#include "vecto/core/modifier_input_intent.hpp"
#include "vecto/core/generated_draw_order.hpp"
#include "vecto/core/text_field_targets.hpp"
#include "vecto/core/point_loom.hpp"
#include "vecto/core/blend_color_space.hpp"
#include "vecto/core/blend_spline.hpp"
#include "vecto/core/curve_interpolation.hpp"
#include "vecto/core/blend_profiles.hpp"
#include "vecto/core/output_intent.hpp"
#include "vecto/core/text_typography_intent.hpp"

#include "vecto/core/animation.hpp"
#include "vecto/core/point_selection_tag.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/cloner_intent.hpp"
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/effector_field_intent.hpp"
#include "vecto/core/fractal_curve.hpp"
#include "vecto/core/pattern_grid.hpp"
#include "vecto/core/qr_code.hpp"
#include "vecto/core/parametric_3d.hpp"
#include "vecto/core/barcode.hpp"
#include "vecto/core/group_intent.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {

enum class PrimitiveKind : std::uint8_t {
#define VECTO_PRIMITIVE(ID, LABEL) ID,
#include "primitive_catalog.inc"
#undef VECTO_PRIMITIVE
};
struct PrimitiveType { PrimitiveKind kind; std::string_view id, label; };
inline constexpr PrimitiveType kPrimitiveTypes[]{
#define VECTO_PRIMITIVE(ID, LABEL) {PrimitiveKind::ID, #ID, LABEL},
#include "primitive_catalog.inc"
#undef VECTO_PRIMITIVE
};
// Kinds whose frame is their owning artboard's (sized at evaluation, no size of their own):
// Background and Material.
[[nodiscard]] constexpr bool artboard_frame_primitive(PrimitiveKind kind) noexcept {
  return kind == PrimitiveKind::background || kind == PrimitiveKind::material;
}

enum class TetrominoShape : std::uint8_t { i, o, t, s, z, j, l };
enum class GridSpacingMode : std::uint8_t { per_step, end_point };

// Centered, nondestructive source intent shared by the six PRIM-001 objects.
// Only fields used by kind are encoded. Evaluation clamps sweeps and counts;
// it never writes normalized values back into this authoritative intent.
struct PrimitiveIntent final : VectoObjectIntent {
  PrimitiveIntent() : VectoObjectIntent("Circle") {}
  PrimitiveKind kind{PrimitiveKind::circle};
  Parametric3DIntent parametric_3d;
  // Tetromino size is the edge length of each of its four equal cells.
  TetrominoShape tetromino_shape{TetrominoShape::t};
  double size{80.0};
  double width{240.0};
  double height{240.0};
  double radius{120.0};
  double inner_radius{60.0};
  double start_angle{-90.0};
  double sweep_angle{90.0};
  std::uint32_t point_count{5};
  // Rose ratio stays authored; only evaluation reduces p/q for exact closure.
  std::uint32_t rose_numerator{5};
  std::uint32_t rose_denominator{1};
  // Maurer Rose: r = R*sin(n*theta), theta = i*d degrees, i = 0..360.
  std::uint32_t maurer_rose_n{7};
  std::uint32_t maurer_rose_d{29};
  // x = width/2 * sin(a*t + phase), y = height/2 * sin(b*t).
  // Frequencies stay authored; evaluation alone reduces their common factor.
  std::uint32_t lissajous_frequency_x{3};
  std::uint32_t lissajous_frequency_y{2};
  double lissajous_phase{90.0};
  // Nested k, k-1, ... hypocycloids share radius/k; Phase drives their poses.
  std::uint32_t hypocycloid_cusps{7};
  std::uint32_t hypocycloid_levels{5};
  double hypocycloid_phase{};
  FractalCurveAlgorithm fractal_algorithm{FractalCurveAlgorithm::hilbert};
  std::uint32_t fractal_order{3};
  // Polygon uses corner_radius. Star uses corner_radius for its outer tips and
  // inner_corner_radius for its valleys. Evaluators clamp radii against local
  // edge lengths without rewriting this authoritative source intent.
  double corner_radius{};
  double inner_corner_radius{};
  // Shared authored dimensions for technical primitives. Arrow uses both;
  // Cross uses thickness. Other kinds leave inactive values at defaults.
  double thickness{40.0};
  double head_length{70.0};
  // Arrow can author matching heads at both ends without baking geometry.
  bool double_sided{};
  double hole_radius{30.0};
  double top_width{140.0};
  double skew{50.0};
  // Deterministic authored seed for procedural primitives such as Cloud and Grid.
  std::uint32_t seed{1};
  // Grid source intent. Width/height are the centered local frame; evaluated
  // line endpoints and their deterministic random transforms remain caches.
  std::uint32_t grid_x_segments{4};
  std::uint32_t grid_y_segments{4};
  GridSpacingMode grid_spacing_mode{GridSpacingMode::per_step};
  bool grid_spacing_linked{true};
  bool grid_vertical_lines{true};
  bool grid_horizontal_lines{true};
  Point grid_random_offset{};
  double grid_random_scale{};
  double grid_random_scale_bias{};
  double grid_random_rotation{};
  PatternGridIntent pattern_grid;
  QrCodeIntent qr_code;
  // A Material's Output Size (procedural-materials.md, MAT-013): texture pixels on its
  // artboard's longer side, one of kMaterialOutputSizes (material_object.hpp). Other
  // kinds ignore it. Output setting, not animated.
  std::uint32_t material_output_size{2048};
  // A Material's Preview Size (MAT-013): the largest texture the canvas, the 3D Preview and
  // material tags draw it at, one of kMaterialPreviewSizes (0: the full Output Size).
  // Rendering to files ignores it. Not animated.
  std::uint32_t material_preview_size{4096};
  // A Material's displacement (shader-graph.md SG-007, 4.7): its Height channel displaces
  // meshes by (height - midlevel) * scale, the scale in document units. Written into the
  // generated Surface Output's Displacement Scale and Midlevel. Animated; other kinds ignore it.
  double material_displacement_scale{10.0};
  double material_displacement_midlevel{0.5};
  BarcodeSettings barcode;
  // Field layers driving shape parameters (primitive_field_targets.hpp). Sampled
  // values are disposable evaluation state, never written back to this intent.
  std::vector<FieldAssignment> field_assignments;
  friend bool operator==(const PrimitiveIntent &,
                         const PrimitiveIntent &) = default;
};
// Whether a primitive lookup found a Rectangle (null-safe).
[[nodiscard]] inline bool is_rectangle(const PrimitiveIntent* primitive) noexcept {
  return primitive && primitive->kind == PrimitiveKind::rectangle;
}

enum class PathPointType : std::uint8_t { sharp, corner, smooth, symmetric };
// Structural rig association. The controller's existing transform channels own
// animation; bind_position is the curve-local reference pose, not a keyed value.
struct PathPointBinding final {
  Uuid controller;
  Point bind_position;
  friend bool operator==(const PathPointBinding&, const PathPointBinding&) = default;
};

struct PathAnchorIntent final {
  Uuid id;
  Point position{};
  std::optional<Point> incoming{};
  std::optional<Point> outgoing{};
  PathPointType type{PathPointType::sharp};
  // Nondestructive Live Corner intent. The source anchor and its incident
  // segments remain authoritative; evaluation trims them and inserts a
  // disposable circular cubic. A disengaged value is an ordinary anchor.
  std::optional<double> corner_radius{};
  std::optional<std::uint32_t> point_id{};
  std::optional<PathPointBinding> binding{};
  friend bool operator==(const PathAnchorIntent &,
                         const PathAnchorIntent &) = default;
};

struct PathContourIntent final {
  Uuid id;
  std::vector<PathAnchorIntent> anchors{};
  // Segment i runs from anchor i to i + 1. A closed contour has one segment
  // per anchor; an open contour has anchors.size() - 1 segments.
  std::vector<Uuid> segments{};
  bool closed{};
  friend bool operator==(const PathContourIntent &,
                         const PathContourIntent &) = default;
};

struct PathIntent : VectoObjectIntent {
  PathIntent() : VectoObjectIntent("Curve") {}
  std::vector<PathContourIntent> contours;
  std::vector<PathPressureKnot> pressure_profile;
  std::vector<PointSelectionTag> point_selection_tags;
  bool even_odd{};
  friend bool operator==(const PathIntent &, const PathIntent &) = default;
};

// Local Z of one 3D Spline anchor: its position and its two handle vectors.
// An anchor without a record lies in the local Z = 0 plane.
struct Spline3DAnchorDepth final {
  Uuid anchor;
  double position{};
  double incoming{};
  double outgoing{};
  friend bool operator==(const Spline3DAnchorDepth &,
                         const Spline3DAnchorDepth &) = default;
};

// A curve whose anchors and handles have X, Y and Z (docs/features/splines-3d.md).
// The PathIntent part is its flattened curve in local X and Y, so point editing
// is shared with 2D paths; `depth` adds local Z by anchor id, in contour order,
// and holds no all-zero record. It is its own object kind with its own store:
// 2D-only consumers look up PathIntent objects and never receive it.
struct Spline3DIntent final : PathIntent {
  Spline3DIntent() { name = "3D Spline"; }
  std::vector<Spline3DAnchorDepth> depth;
  friend bool operator==(const Spline3DIntent &, const Spline3DIntent &) = default;
};

inline constexpr std::size_t kMaximumPointCloudPoints = 100000;
inline constexpr double kMaximumPointCloudCoordinate = 1000000000.0;

struct PointCloudPoint final {
  Uuid id;
  Point position{};
  double rotation{};
  double value{1.0};
  Point scale{1.0,1.0};
  double opacity{1.0};
  Color color{255,255,255,255};
  double hue{}, saturation{}, lightness{};
  // Evaluated full affine linear part preserves shear/reflection. Position stays
  // separate so manual brush translation does not invalidate the linear part.
  std::optional<std::array<double,4>> linear{};
  // Source-local correspondence, independent of storage order and UUID identity.
  std::optional<std::uint32_t> point_id{};
  // Generated depth (Position Z, Rotation X/Y, Scale Z) a Point-Cloud Cloner passes on to
  // its clones; it acts only inside a 3D Layer and is never authored on manual points.
  SpatialTransformIntent depth{};
  friend bool operator==(const PointCloudPoint&, const PointCloudPoint&) = default;
};

// Shared point-source capabilities; generated output is never document state.
struct PointSourceIntent : VectoObjectIntent {
  explicit PointSourceIntent(std::string name) : VectoObjectIntent(std::move(name)) {}
  std::vector<EffectorAssignment> effectors;
  Color display_color{103, 181, 166, 255};
  double display_size{3.0};
  bool show_orientation{};
  friend bool operator==(const PointSourceIntent&, const PointSourceIntent&) = default;
};

struct PointCloudIntent final : PointSourceIntent {
  PointCloudIntent() : PointSourceIntent("Manual Point Cloud") {}
  std::vector<PointCloudPoint> points;
  friend bool operator==(const PointCloudIntent&, const PointCloudIntent&) = default;
};

struct PointGeneratorIntent final : PointSourceIntent, PointGenerationIntent {
  PointGeneratorIntent() : PointSourceIntent("Point Generator") {
    cloner_distribution=ClonerDistribution::grid;
    cloner_area_shape=ClonerAreaShape::rectangle;
    cloner_area_placement=ClonerAreaPlacement::random;
    cloner_area_count=100;cloner_area_seed=1;
    cloner_path_count=100;cloner_path_method=ClonerPathMethod::even;
    cloner_path_range_scope=ClonerPathRangeScope::across_contours;
    cloner_path_orientation=ClonerPathOrientation::tangent;
  }
  friend bool operator==(const PointGeneratorIntent&, const PointGeneratorIntent&) = default;
};
[[nodiscard]] bool valid_point_source(const PointSourceIntent&) noexcept;
[[nodiscard]] bool valid_point_generator(const PointGeneratorIntent&) noexcept;

// Authoritative Artistic Text placement. Shaped glyphs, arc-length tables,
// tangents, and mapped outlines remain disposable evaluated state.
struct ArtisticTextPathIntent final {
  Uuid path;
  std::size_t contour{};
  double start{};
  double end{1.0};
  double normal_offset{};
  bool flip_direction{};
  bool deform{};
  friend bool operator==(const ArtisticTextPathIntent&,
                         const ArtisticTextPathIntent&) = default;
};

struct TextSpan final {
  std::size_t start{};
  std::size_t end{};
  TextStyleOverride style;
  friend bool operator==(const TextSpan &, const TextSpan &) = default;
};

struct TextIntent final : VectoObjectIntent {
  TextIntent() : VectoObjectIntent("Text") {}
  std::string content;
  FontRequest font;
  std::vector<LinkedFont> linked_fonts;
  double size{48.0};
  double tracking{};
  double leading{1.2};
  TextAlignment alignment{TextAlignment::start};
  TextLayoutMode layout_mode{TextLayoutMode::point};
  double frame_width{};
  double frame_height{};
  std::optional<ArtisticTextPathIntent> path_binding;
  std::vector<TextSpan> spans;
  TextTypographyValues typography;
  std::vector<TextFormattingRange> formatting_ranges;
  std::vector<CharacterSelectionSet> character_selections;
  // Ordered generator processors. Character/Word grouping is stored on each
  // relationship, never as a global typography mode.
  std::vector<EffectorAssignment> effectors;
  // Paint order of the characters (glyph clusters).
  GeneratedDrawOrder draw_order{GeneratedDrawOrder::automatic};
  std::uint32_t draw_order_seed{};  // Random Draw Order
  // Field layers driving Text Content, size, tracking and colors (text_field_targets.hpp,
  // data-sources.md 9.5, 9.6). Sampled values are disposable evaluation state, never
  // written back. A numeric Text Content result prints with Decimals and Decimal sign.
  std::vector<FieldAssignment> field_assignments;
  TextFieldDecimals field_decimals{TextFieldDecimals::automatic};
  DataDecimal field_decimal_sign{DataDecimal::point};
  friend bool operator==(const TextIntent &, const TextIntent &) = default;
};

enum class BendAxis : std::uint8_t { horizontal, vertical };
enum class BendMode : std::uint8_t { limited, unlimited };
enum class SplineFitMode : std::uint8_t { stretch, keep_size };
enum class SplineBoundaryMode : std::uint8_t { extend, clamp };
enum class DeformerTargets : std::uint8_t {
  geometry,
  material,
  geometry_and_material
};
// Where a Wave lays out its cycles: along each contour, across the cage axis (Linear),
// outward from the cage center (Radial) or around it (Angular).
enum class DeformerSpaceMode : std::uint8_t { along_curve, field_2d, radial, angular };
enum class RangeDistribution : std::uint8_t { simultaneous, sequential };
enum class DeformerKind : std::uint8_t {
  bend,
  wave,
  twist,
  taper,
  envelope,
  perspective,
  grid_warp,
  noise,
  spline,
  curl,
  bulge_pinch,
  circle_inversion,
  mobius,
  julia,
  spirograph,
  stroke_width,
  grid_snap,
  inflate,
  angle_snap,
  slice_extend,
  fit_curve,
  rig_binding
};
enum class NoiseDirection : std::uint8_t { normal, angle };
// Envelope corner interpretation (envelope_coordinates.hpp; motion-tracking.md 8.2).
enum class EnvelopeCoordinateMode : std::uint8_t { normalized, destinations };
// Envelope interior: the bilinear quadrilateral map, or the homography of the cage onto its four
// corners (perspective-exact, cubics adaptively subdivided; envelope_coordinates.hpp).
enum class EnvelopeInterpolation : std::uint8_t { bilinear, perspective };

struct GridWarpKnot final {
  Uuid id;
  // Normalized output position and normalized U/V derivative handles. Identity
  // grids use position=(column/(columns-1), row/(rows-1)).
  Point position{};
  Point handle_u{};
  Point handle_v{};
  bool linked{true};
  friend bool operator==(const GridWarpKnot &, const GridWarpKnot &) = default;
};

// Shared nondestructive intent for the geometric deformer family. The
// historical BendIntent name remains API-compatible while `kind` selects the
// evaluator. Parameters that do not apply to the selected kind remain source
// intent so switching kinds never destroys prior settings.
inline std::vector<SplineProfilePoint> default_radial_profile() {
  return {{make_uuid_v7(), 0.0, 1.0, {}, {1.0 / 3.0, 0.0}},
          {make_uuid_v7(), 1.0, 0.0, {-1.0 / 3.0, 0.0}, {}}};
}

struct BendIntent final : VectoObjectIntent {
  BendIntent() : VectoObjectIntent("Bend") {}
  PackingIntent packing;
  std::vector<FieldAssignment> field_assignments;
  ModifierInput input;
  std::optional<Uuid> weight_map_id;
  SpirographIntent spirograph;
  InflateIntent inflate;
  FitCurveIntent fit_curve;
  SliceExtendIntent slice_extend;
  RigBindingIntent rig_binding;
  DeformerKind kind{DeformerKind::bend};
  // Independent geometry/material channels. This is the only authoritative
  // material-deformation state; transported coordinates remain evaluated data.
  DeformerTargets targets{DeformerTargets::geometry_and_material};
  // Wave may follow contours or use a continuous cage-space map (Linear, Radial,
  // Angular) suitable for geometry and material transport.
  DeformerSpaceMode space_mode{DeformerSpaceMode::along_curve};
  WaveShapeIntent wave;
  double strength{};
  double amplitude{24.0};
  double frequency{3.0};
  double phase{};
  double amount{50.0};
  double stroke_width_scale{1.0};
  Point grid_snap_spacing{20.0, 20.0};
  Point grid_snap_offset{};
  bool grid_snap_fuse{};
  double angle_snap_step{45.0};
  double angle_snap_strength{100.0};
  BendAxis axis{BendAxis::horizontal};
  BendMode mode{BendMode::limited};
  double width{320.0};
  double height{240.0};
  double start{};
  double end{1.0};

  // Envelope corners are normalized modifier-cage positions in clockwise order;
  // Destinations mode reads them as modifier-local positions instead (Step-sampled mode).
  std::array<Point, 4> envelope_corners{
      {{0.0, 0.0}, {1.0, 0.0}, {1.0, 1.0}, {0.0, 1.0}}};
  EnvelopeCoordinateMode envelope_coordinate_mode{EnvelopeCoordinateMode::normalized};
  EnvelopeInterpolation envelope_interpolation{EnvelopeInterpolation::bilinear};  // Step-sampled
  double perspective_horizontal{};
  double perspective_vertical{};
  std::uint32_t grid_columns{4};
  std::uint32_t grid_rows{4};
  std::vector<GridWarpKnot> grid_knots;

  ScalarNoiseSettings noise{.remap = {
      {make_uuid_v7(), 0.0, -1.0, {}, {1.0 / 3.0, 2.0 / 3.0}},
      {make_uuid_v7(), 1.0, 1.0, {-1.0 / 3.0, -2.0 / 3.0}, {}}}};
  NoiseDirection noise_direction_mode{NoiseDirection::normal};
  double noise_strength{20.0};
  // Scalar families emit [-0.5, 0.5] before this signed bias. Curl Flow uses
  // 0.5 + offset as its bounded vector magnitude; signed Strength reverses
  // flow.
  double noise_offset{};
  double noise_direction{}; // Fixed-angle direction in degrees.
  std::uint32_t noise_iterations{1};

  std::optional<Uuid> spline;
  std::optional<Uuid> rail;
  double spline_offset{};
  SplineFitMode spline_fit{SplineFitMode::stretch};
  SplineBoundaryMode spline_boundary{SplineBoundaryMode::clamp};
  bool spline_orient{true};
  bool spline_reverse{};
  bool spline_stretch_to_rail{};
  bool spline_align_baseline{true};
  double spline_scale{1.0};
  double spline_rotation{};
  double spline_normal_offset{};
  std::vector<SplineProfilePoint> spline_scale_profile{default_trim_profile()};
  std::vector<SplineProfilePoint> spline_rotation_profile{default_trim_profile()};

  // Curl uses the same visible range model as Trim. The portions outside the
  // retained [start,end] interval are rebuilt from the boundary tangents.
  bool curl_start{true};
  bool curl_end{true};
  bool curl_start_flip{};
  bool curl_end_flip{};
  double curl_offset{};
  RangeDistribution curl_distribution{RangeDistribution::simultaneous};
  double curl_coil{};
  double curl_amount{1.0};
  bool curl_connected_network{};

  Point radial_center{0.5, 0.5};
  double radial_radius{0.5};
  // Circle inversion uses the same local center/radius. The center limit is a
  // fraction of that radius; inside it the reciprocal map continues linearly.
  double inversion_strength{1.0};
  double inversion_center_limit{0.05};
  MobiusIntent mobius;
  JuliaIntent julia;
  double radial_scale{0.0};
  double radial_rotation{0.0};
  std::vector<SplineProfilePoint> radial_scale_profile{default_radial_profile()};
  std::vector<SplineProfilePoint> radial_rotation_profile{default_radial_profile()};
  friend bool operator==(const BendIntent &, const BendIntent &) = default;
};

enum class BooleanMode : std::uint8_t {
  union_,
  difference,
  intersection,
  xor_,
  // Concatenates operand contours without resolving their topology.
  compound,
  // Difference whose removed regions leave the base's far side along each
  // cutter's travel direction.
  punch
};

enum class CompoundWindingRule : std::uint8_t { non_zero, even_odd };
// Punch exit: the first boundary the ray leaves, or the last one on the ray.
enum class PunchExit : std::uint8_t { first, through };
// Punch output: merged into the base, or kept as separate contours.
enum class PunchOutput : std::uint8_t { bulge, slug };

struct BooleanIntent final : VectoObjectIntent {
  BooleanIntent() : VectoObjectIntent("Boolean") {}
  BooleanMode mode{BooleanMode::union_};
  CompoundWindingRule compound_winding_rule{CompoundWindingRule::non_zero};
  // Punch travel in Boolean space, degrees clockwise from +X. With Use Motion
  // it applies only while a cutter has no keyed transform travel.
  double punch_direction{0.0};
  bool punch_use_motion{true};
  PunchExit punch_exit{PunchExit::first};
  PunchOutput punch_output{PunchOutput::bulge};
  friend bool operator==(const BooleanIntent &,
                         const BooleanIntent &) = default;
};

// Stable source correspondence for one canonical cubic pair. Geometry generated
// from these IDs is evaluated data and is never serialized back into the paths.
struct BlendSegmentPair final {
  Uuid source_a;
  Uuid source_b;
  friend bool operator==(const BlendSegmentPair&,
                         const BlendSegmentPair&) = default;
};

enum class BlendSpacingMode : std::uint8_t {
  smooth_color,
  specified_distance,
  specified_steps
};

enum class BlendAlign : std::uint8_t { page, path };

inline constexpr double kBlendRangeOffsetLimit = 1000000.0;

struct BlendIntent final : VectoObjectIntent {
  BlendIntent() : VectoObjectIntent("Blend") {}
  // Ordered generator-oriented processors. Geometry children remain the Blend
  // sources; Effector children are structural assignment rows, not sources.
  std::vector<EffectorAssignment> effectors;
  std::optional<Uuid> source_a;
  std::optional<Uuid> source_b;
  std::optional<Uuid> start_anchor_a;
  std::optional<Uuid> start_anchor_b;
  // Evaluated contour indices preserve correspondence for procedural sources
  // that intentionally have no authoritative path-anchor UUIDs.
  std::uint32_t start_index_a{};
  std::uint32_t start_index_b{};
  bool reverse_a{};
  bool reverse_b{};
  std::vector<BlendSegmentPair> segment_pairs;
  BlendSpacingMode spacing_mode{BlendSpacingMode::specified_steps};
  BlendColorSpace color_space{BlendColorSpace::oklch};
  bool longest_hue_route{};
  // Curves through three or more sources: transforms and step centers (Shape)
  // and solid paint colors (Color).
  BlendSpline shape_spline{BlendSpline::akima};
  BlendSpline color_spline{BlendSpline::akima};
  std::vector<SplineProfilePoint> fill_profile{default_blend_profile()};
  std::vector<SplineProfilePoint> stroke_profile{default_blend_profile()};
  std::vector<SplineProfilePoint> shape_profile{default_blend_profile()};
  std::uint32_t intermediate_count{3};
  double distance{20.0};
  BlendAlign align{BlendAlign::page};
  bool reverse_spine{};
  bool reverse_stacking{};
  // Sorts the stacked steps after Reverse Stacking.
  GeneratedDrawOrder draw_order{GeneratedDrawOrder::automatic};
  std::uint32_t draw_order_seed{};  // Random Draw Order
  // Applies the Blend's own effect stack once to its merged output.
  bool combine_effects{true};
  std::optional<Uuid> spine;
  // The window of the source chain or spine the Blend occupies, as fractions of
  // its length; Offset slides the window. Map Full off, the window cuts the
  // Blend; on, the complete transition fits inside the window. Wrap off, what
  // slides past an end disappears; on, it comes back at the other end.
  double range_start{0.0};
  double range_end{1.0};
  double range_offset{0.0};
  bool range_map_full{};
  bool range_wrap{};
  friend bool operator==(const BlendIntent&, const BlendIntent&) = default;
};

inline bool same_blend_geometry(const BlendIntent& a, const BlendIntent& b) {
  auto normalized = a;
  normalized.color_space = b.color_space;
  normalized.longest_hue_route = b.longest_hue_route;
  normalized.color_spline = b.color_spline;
  normalized.fill_profile = b.fill_profile;
  normalized.stroke_profile = b.stroke_profile;
  return normalized == b;
}

enum class GenerateModifierKind : std::uint8_t {
  path_offset,
  path_outline,
  sdf_blend,
  extrude,
  grid_split,
  resampler,
  rounding,
  vertex_bevel,
  trim,
  overlap_trim,
  cross_cut,
  knife,
  extend_curve,
  symmetry,
  subdivide,
  segmentize,
  interpolate,
  weld,
  bridge,
  close_gaps,
  triangulate,
  delaunay,
  flow_trails,
  convex_hull,
  connect_nearest,
  cloner,
  automata,
  packing,
  circle_packing,
  puzzle,
  halftone,
  image_trace,
  point_loom,
  minimum_spanning_tree, shortest_path, space_colonization,
  diffusion_limited_aggregation, differential_growth, physarum, eden_growth, morph,
  edge_highlight,
  maze,
  maze_solution,
  trail,
  speed_lines,
  particle_system,
  bezier_handles,
  repeat,
  repeat_step,
  transform
};
[[nodiscard]] constexpr bool clones_child_sources(GenerateModifierKind kind) noexcept {
  return kind == GenerateModifierKind::cloner || kind == GenerateModifierKind::automata;
}
// Generators whose output parts (GenerateRole) each paint with their own part-tagged
// appearance entries (AppearancePart): Bezier Handles' Anchors, Handles and Lines.
[[nodiscard]] constexpr bool generate_appearance_parts(GenerateModifierKind kind) noexcept {
  return kind == GenerateModifierKind::bezier_handles;
}
// Generators whose output is a population of overlapping members with a Draw Order.
[[nodiscard]] constexpr bool generates_ordered_members(GenerateModifierKind kind) noexcept {
  using enum GenerateModifierKind;
  return clones_child_sources(kind) || kind == repeat || kind == packing || kind == circle_packing || kind == halftone ||
         kind == image_trace || kind == speed_lines || kind == trail || kind == point_loom;
}
enum class GenerateLineJoin : std::uint8_t { miter, round, bevel };
enum class VertexBevelStyle : std::uint8_t { chamfer, rounded };
struct VertexBevelIntent final {
  double radius{12.0};
  double minimum_angle{};
  double maximum_angle{150.0};
  double patch_bias{};
  VertexBevelStyle style{VertexBevelStyle::chamfer};
  friend bool operator==(const VertexBevelIntent&, const VertexBevelIntent&) = default;
};
enum class OutlineOutputMode : std::uint8_t { band, contour };
enum class OutlineAlignment : std::uint8_t { inside, center, outside };
enum class ExtrudeProjection : std::uint8_t { parallel, perspective };
enum class ResampleMode : std::uint8_t { adaptive, uniform, smooth_uniform };
enum class ExtendCurveMode : std::uint8_t { natural, linear, soft, reflective, arc };
inline constexpr std::uint32_t kMaximumExtendStabilizationFrames = 30;
enum class SymmetryPattern : std::uint8_t { repeat, alternating };

inline constexpr std::uint32_t kMaximumConnectNearestLinks = 32;
inline constexpr double kMaximumConnectNearestDistance = 1'000'000.0;

// Inactive kind parameters remain intact for nondestructive kind changes.
struct GenerateModifierIntent final : VectoObjectIntent, ClonerIntent, GridSplitIntent {
  AutomataSettings automata;
  LoomConnection loom_connection{LoomConnection::point_ids};
  LoomSpline loom_spline{LoomSpline::linear};
  bool loom_closed{};  // Pivots only: the strand returns to the first pivot.
  GenerateModifierIntent() : VectoObjectIntent("Path Offset") {}
  PackingIntent packing;
  CirclePackingIntent circle_packing;
  PuzzleIntent puzzle;
  HalftoneIntent halftone{.remap = {}};
  SpeedLinesIntent speed_lines;
  ImageTraceIntent image_trace;
  MazeIntent maze;
  TrailIntent trail;
  ParticleIntent particles;
  GrowthIntent growth;
  RepeatIntent repeat;
  TransformModifierIntent transform_modifier;
  // Paint order of generated members; shown for kinds where generates_ordered_members holds.
  GeneratedDrawOrder draw_order{GeneratedDrawOrder::automatic};
  std::uint32_t draw_order_seed{};  // Random Draw Order
  std::vector<FieldAssignment> field_assignments;
  ModifierInput input;
  std::optional<Uuid> weight_map_id;
  GenerateModifierKind kind{GenerateModifierKind::path_offset};
  double distance{8.0};
  GenerateLineJoin line_join{GenerateLineJoin::round};
  OutlineOutputMode outline_mode{OutlineOutputMode::band};
  bool separated{};
  OutlineAlignment alignment{OutlineAlignment::center};
  double outline_offset{};
  double outline_width{8.0};
  EdgeHighlightIntent highlight;
  double strength{50.0};
  double morph_progress{};
  bool knife_outline_cut_edges{};
  double direction{45.0};
  bool extrude_show_sides{true};
  bool extrude_show_rear{true};
  ExtrudeProjection projection{ExtrudeProjection::parallel};
  Point vanishing_point{};
  double focal_length{800.0};
  ResampleMode resample_mode{ResampleMode::adaptive};
  double tolerance{0.5};
  double spacing{10.0};
  double radius{12.0};
  bool shared_limit{true};
  VertexBevelIntent vertex_bevel;
  BezierHandlesIntent bezier_handles;
  double start{};
  double end{1.0};
  double range_offset{};
  RangeDistribution distribution{RangeDistribution::simultaneous};
  TrimRepetitionIntent trim;
  CrossCutIntent cross_cut;
  ExtendCurveMode extend_mode{ExtendCurveMode::natural};
  double extend_distance{50.0};
  bool extend_start{true};
  bool extend_end{true};
  bool extend_stabilize{true};
  std::uint32_t extend_frames_back{2};
  std::uint32_t extend_frames_forward{2};
  Point symmetry_center{};
  std::uint32_t symmetry_axes{1};
  double symmetry_angle{};
  SymmetryPattern symmetry_pattern{SymmetryPattern::alternating};
  bool symmetry_trim_overlap{};
  std::uint32_t subdivisions{2};
  double segment_length{10.0};
  // Interpolate's own settings; Resampler, Subdivide and Segmentize share `interpolation`,
  // which keeps their curves by default.
  CurveInterpolationIntent interpolate{CurveInterpolation::smooth, 0.0, 100.0};
  CurveInterpolationIntent interpolation;
  double weld_distance{2.0};
  double bridge_max_distance{100.0};
  double bridge_curvature{};
  double close_gap_distance{10.0};
  bool close_gap_smooth{};
  std::uint32_t target_triangles{24};
  double delaunay_density{0.35};
  std::uint32_t trail_copies{12};
  double trail_strength{20.0};
  double trail_normal_offset{};
  OutlineAlignment trail_alignment{OutlineAlignment::center};
  bool trail_noise_enabled{true};
  ScalarNoiseSettings trail_noise;
  std::uint32_t trail_seed{};
  std::uint32_t trail_warp_detail{4};
  std::array<double, 3> trail_profile{0.0, 0.5, 1.0};
  // Connect Nearest stores graph controls only. Input curve samples and Point
  // Cloud positions remain owned by its children and are evaluated on demand.
  double connect_max_distance{250.0};
  std::uint32_t connect_links{1};

  // Shared by creation, deserialization defaults and authored-field resets.
  FillIntent primary_fill{.color = {76, 141, 255, 255}};
  FillIntent secondary_fill{.color = {44, 92, 180, 255}};
  FillIntent tertiary_fill{.color = {132, 180, 255, 255}};
  friend bool operator==(const GenerateModifierIntent &,
                         const GenerateModifierIntent &) = default;
};

// A per-Instance value of one property of a node of its source (INSTANCE-002,
// instance_overrides.hpp). Every other property stays linked to the source.
struct InstanceOverride final {
  Uuid id;                  // names its track: instance.override.<id>
  std::vector<Uuid> path;   // source nodes down to the target
  std::string property;     // the target's authored property address
  AnimationValue value{0.0};
  friend bool operator==(const InstanceOverride&, const InstanceOverride&) = default;
};

struct InstanceIntent final : VectoObjectIntent {
  InstanceIntent() : VectoObjectIntent("Instance") {}
  Uuid source;
  std::vector<InstanceOverride> overrides;
  // Children are hierarchy modifiers applied after the referenced branch.
  friend bool operator==(const InstanceIntent &,
                         const InstanceIntent &) = default;
};

struct ArtboardIntent final {
  Uuid id;
  std::string name{"Artboard"};
  double width{1920.0};
  double height{1080.0};
  TransformIntent transform{};
  Color background{255, 255, 255, 255};
  bool transparent_background{true}; // Retain the color when background is disabled.
  // Edges whose crossing content and wrapping FX repeat on the opposite side; not animated.
  ArtboardSeamless seamless{ArtboardSeamless::off};
  Visibility visibility{Visibility::on};
  LockScopes locks{};
  TimelineIntent timeline{};
  std::optional<EditorialContainer> editorial;
  // Sequence markers in timeline time: bookmarks, and dialogue notes when they span frames.
  std::vector<EditorialMarker> markers;
  RasterExportPreset output_preset{};
  ArtboardSettings settings;
  ArtboardAudioOutput audio_output;
  std::vector<Uuid> children;
  std::vector<RenderSetting> render_settings{[] {
    RenderSetting setting; setting.batch_selected = true; return setting;
  }()};
  bool batch_selected{};
  std::optional<Uuid> output_camera;
  friend bool operator==(const ArtboardIntent &,
                         const ArtboardIntent &) = default;
};

[[nodiscard]] inline Color artboard_background(const ArtboardIntent& board) noexcept {
  return board.transparent_background ? Color{0,0,0,0} : board.background;
}

struct HierarchyTarget final {
  Uuid artboard;
  std::optional<Uuid> parent{};
  std::size_t index{};
  // UI transfers between artboards retain page coordinates, independent of canvas layout.
  bool preserve_artboard_coordinates{};
};

} // namespace vecto::core
