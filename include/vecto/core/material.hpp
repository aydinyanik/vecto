#pragma once

#include "vecto/core/document_primitives.hpp"
#include "vecto/core/noise.hpp"
#include "vecto/core/blend_color_space.hpp"
#include "vecto/core/curvature_settings.hpp"
#include "vecto/core/thickness_settings.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
enum class PathGradientMode : std::uint8_t;

// Slice 007 material intent is renderer-independent. Generated shaders, lookup
// tables, mapping fields, and sampled pixels are disposable evaluator caches.
enum class FillMaterialType : std::uint8_t {
  solid,
  linear_gradient,
  radial_gradient,
  conic_gradient,
  diamond_gradient,
  noise,
  // Legacy material discriminators remain loadable and switch to `noise` on
  // the first family/settings edit.
  perlin_fbm,
  worley,
  sdf_gradient,
  index_gradient,
  freeform_gradient,
  // Repeats a referenced Pattern object's tile (docs/features/patterns.md).
  pattern,
  // Ramp position from a scalar the evaluated item carries (fluid speed, foam...).
  data_gradient,
  // Ramp position from the shared curvature/proximity analysis of the fill's own
  // silhouette or its Source (docs/slices/CURV-001-curvature-proximity-field.md).
  curvature,
  // Ramp position from the exact local thickness (largest inscribed disk) of the
  // fill's own silhouette or its Source (docs/features/thickness.md).
  thickness,
  unknown,
};

// Scalar channels a Data Gradient reads from its evaluated item. Lengths are
// document units; speeds document units per second.
enum class DataGradientChannel : std::uint8_t { speed, vorticity, age, depth, foam };
inline constexpr std::size_t kDataGradientChannelCount = 5;

enum class MappingSpace : std::uint8_t { object_bounds, world };
enum class GradientExtendMode : std::uint8_t { pad, repeat, reflect };
enum class SdfPivotMode : std::uint8_t { source_center, fill_center };
enum class SdfScaleMode : std::uint8_t { euclidean, anisotropic };
enum class GradientStopArrangement : std::uint8_t { even, reverse, double_cycle };
// Index gradients place members at i/(count-1) (Ends: the first and last members
// take the end colors) or i/count (Loop: an Offset turn cycles evenly).
enum class IndexGradientSpacing : std::uint8_t { ends, loop };

// Ramp window of every ramp-based gradient. Scale stretches the ramp about Pivot
// (both in ramp coordinates along the mapping, 0 the start and 1 the end); Spread
// fills outside the stretched ramp. Offset, one unit per stretched ramp length,
// then slides a Repeat/Reflect pattern, or turns a Pad ramp's colors in a loop,
// without moving the mapping.
struct GradientRampWindow final {
  double offset{};
  double scale{1.0};
  double pivot{};
  [[nodiscard]] bool identity() const noexcept;
  friend bool operator==(const GradientRampWindow&, const GradientRampWindow&) = default;
};
// Object: the tile follows the filled object. Canvas: the tile is fixed in document space.
enum class PatternPaintMapping : std::uint8_t { object, canvas };

// GradientStop and its interpolation live in document_primitives.hpp (graph nodes store them).
// A known interpolation and a midpoint inside its bounds (NaN fails).
[[nodiscard]] inline bool valid_gradient_stop_shape(const GradientStop& stop) noexcept {
  return stop.interpolation <= GradientStopInterpolation::sharp && stop.midpoint >= kGradientMidpointMinimum &&
      stop.midpoint <= kGradientMidpointMaximum;
}

// The power that moves a section's center from 0.5 to `midpoint`.
[[nodiscard]] inline double gradient_midpoint_exponent(double midpoint) noexcept {
  const double m = std::clamp(midpoint, kGradientMidpointMinimum, kGradientMidpointMaximum);
  return m == 0.5 ? 1.0 : std::log(0.5) / std::log(m);
}

// The blend weight toward stop `to` at `amount` (0..1) through the section that
// ends at it, using that stop's interpolation and midpoint. The GPU ramp shader
// (skia_gradient_ramp.inc) mirrors this function.
[[nodiscard]] inline double gradient_stop_blend(const GradientStop& to, double amount) noexcept {
  if (amount <= 0.0) return 0.0;
  if (amount >= 1.0) return 1.0;
  if (to.interpolation == GradientStopInterpolation::sharp) return 0.0;
  const double exponent = gradient_midpoint_exponent(to.midpoint);
  const double u = exponent == 1.0 ? amount : std::pow(amount, exponent);
  switch (to.interpolation) {
    case GradientStopInterpolation::smooth: return u * u * (3.0 - 2.0 * u);
    case GradientStopInterpolation::ease_in: return u * u;
    case GradientStopInterpolation::ease_out: return 1.0 - (1.0 - u) * (1.0 - u);
    default: return u;
  }
}
// A stop inserted at `offset` splits the section it lands in and takes that
// section's interpolation (its end stop's), so a Sharp or eased section keeps its look.
[[nodiscard]] inline GradientStopInterpolation inserted_stop_interpolation(
    const std::vector<GradientStop>& stops, double offset) noexcept {
  const GradientStop* after = nullptr;
  for (const auto& stop : stops)
    if (stop.offset > offset && (!after || stop.offset < after->offset)) after = &stop;
  return after ? after->interpolation : GradientStopInterpolation::linear;
}

// Mirrors ordered stops about the ramp center. A section's shape moves to its new
// end stop with Ease In and Ease Out swapped and the midpoint mirrored; a section
// into a Sharp stop still holds its first color, so its hard edge moves to the other end.
inline void reverse_gradient_stops(std::vector<GradientStop>& stops) {
  if (stops.empty()) return;
  std::ranges::reverse(stops);
  // The old first stop, now last, had no section; its unused shape moves to the front.
  const auto unused_interpolation = stops.back().interpolation;
  const auto unused_midpoint = stops.back().midpoint;
  for (std::size_t index = stops.size() - 1; index > 0; --index) {
    auto& stop = stops[index];
    const auto& owner = stops[index - 1];
    stop.interpolation = owner.interpolation == GradientStopInterpolation::ease_in ? GradientStopInterpolation::ease_out
        : owner.interpolation == GradientStopInterpolation::ease_out ? GradientStopInterpolation::ease_in
        : owner.interpolation;
    stop.midpoint = 1.0 - owner.midpoint;
  }
  stops.front().interpolation = unused_interpolation;
  stops.front().midpoint = unused_midpoint;
  for (auto& stop : stops) stop.offset = 1.0 - stop.offset;
}

// True when every section blends linearly through its center, the shape native
// two-color gradient formats can represent exactly.
[[nodiscard]] inline bool gradient_stops_linear(const std::vector<GradientStop>& stops) noexcept {
  return std::ranges::all_of(stops, [](const GradientStop& stop) {
    return stop.interpolation == GradientStopInterpolation::linear && stop.midpoint == 0.5;
  });
}

// Authored rest-space points. Transported positions belong to the evaluated mesh.
struct FreeformGradientPoint final {
  Uuid id;
  Point uv{0.5, 0.5};
  Color color{};
  double opacity{1.0};
  friend bool operator==(const FreeformGradientPoint&, const FreeformGradientPoint&) = default;
};

struct GradientSample final {
  double offset{};
  Color color{};
  friend bool operator==(const GradientSample&, const GradientSample&) = default;
};

struct SampledGradientIntent final {
  std::vector<GradientSample> raw_stops;
  std::uint16_t color_count{2};
  friend bool operator==(const SampledGradientIntent&,
                         const SampledGradientIntent&) = default;
};

struct FillMaterialIntent final {
  FillMaterialType type{FillMaterialType::solid};
  std::string type_discriminator{"solid"};
  std::uint32_t version{1};
  MappingSpace mapping_space{MappingSpace::object_bounds};
  AffineTransform mapping_transform{};
  GradientExtendMode extend{GradientExtendMode::pad};
  // CPANEL-004: color space the ramp interpolates stops in (OKLCH by default).
  BlendColorSpace interpolation{BlendColorSpace::oklch};
  bool longest_hue_route{};
  double ramp_offset{};
  double ramp_scale{1.0};
  double ramp_pivot{};
  IndexGradientSpacing index_spacing{IndexGradientSpacing::ends};
  bool index_reverse{};
  std::vector<GradientStop> stops{};
  std::vector<FreeformGradientPoint> freeform_points{};
  std::optional<SampledGradientIntent> sampling{};
  // Canonical settings for the unified Noise material. The same intent type is
  // shared with Fields and Noise Effectors; mapping remains material-owned.
  ScalarNoiseSettings noise{};
  // Legacy Perlin/Worley payload retained solely for lossless old-file reads.
  std::uint32_t seed{};
  double scale{1.0};
  std::uint8_t octaves{1};
  double lacunarity{2.0};
  double gain{0.5};
  // Maximum inward distance, in evaluated object-local document units, over
  // which an SDF gradient traverses its ramp. SDF does not evaluate the shared
  // mapping fields; they remain dormant only to restore gradient handles when
  // the user switches back to a coordinate-based gradient.
  double distance{50.0};
  // Empty means the fill's own evaluated silhouette. A reference may identify
  // any geometry-producing Object Manager node, including a nested node.
  std::optional<Uuid> sdf_source{};
  // Non-destructive source-contour transform in painted-owner-local units.
  // Pivot offset is relative to the selected source/fill bounds center.
  Point sdf_offset{};
  double sdf_rotation{};
  Point sdf_scale{1.0, 1.0};
  SdfPivotMode sdf_pivot{SdfPivotMode::source_center};
  Point sdf_pivot_offset{};
  SdfScaleMode sdf_scale_mode{SdfScaleMode::euclidean};
  // Pattern paint: an explicit Pattern object reference and the tile placement,
  // in object-local (Object) or document (Canvas) units.
  std::optional<Uuid> pattern_source{};
  PatternPaintMapping pattern_mapping{PatternPaintMapping::object};
  Point pattern_offset{};
  double pattern_scale{1.0};
  double pattern_rotation{};
  // Data Gradient: the channel value at `data_low` starts the ramp, `data_high` ends it.
  DataGradientChannel data_channel{DataGradientChannel::speed};
  double data_low{0.0};
  double data_high{1.0};
  // Curvature Fill: its own Source (empty: Self), the Field's analysis settings (shared
  // defaults and ranges), ramp mapping and proximity occluders. Dormant settings and
  // the SDF source/transform persist across type switches independently.
  std::optional<Uuid> curvature_source{};
  CurvatureSettings curvature{};
  CurvatureRampMapping curvature_mapping{CurvatureRampMapping::influence};
  std::vector<Uuid> curvature_occluders{};
  // Thickness Fill: its own Source (empty: Self) and the Thickness Field's settings.
  std::optional<Uuid> thickness_source{};
  ThicknessSettings thickness{};
  std::string opaque_payload{};
  friend bool operator==(const FillMaterialIntent&, const FillMaterialIntent&) = default;
};

[[nodiscard]] std::vector<GradientStop> default_gradient_stops(Color color = {76, 141, 255, 255});

struct MaterialProperties final {
  std::optional<FillMaterialType> type{};
  std::optional<AffineTransform> mapping_transform{};
  std::optional<GradientExtendMode> extend{};
  std::optional<BlendColorSpace> interpolation{};
  std::optional<bool> longest_hue_route{};
  std::optional<double> ramp_offset{}, ramp_scale{}, ramp_pivot{};
  std::optional<IndexGradientSpacing> index_spacing{};
  std::optional<bool> index_reverse{};
  std::optional<std::uint32_t> seed{};
  std::optional<double> scale{};
  std::optional<std::uint8_t> octaves{};
  std::optional<double> lacunarity{};
  std::optional<double> gain{};
  std::optional<ScalarNoiseSettings> noise{};
  std::optional<double> distance{};
  std::optional<Point> sdf_offset{};
  std::optional<double> sdf_rotation{};
  std::optional<Point> sdf_scale{};
  std::optional<SdfPivotMode> sdf_pivot{};
  std::optional<Point> sdf_pivot_offset{};
  std::optional<SdfScaleMode> sdf_scale_mode{};
  std::optional<ScalarNoiseProperties> noise_settings{}; // transient per-field edit
  // Partial axes preserve each selected owner's unedited companion.
  std::optional<double> sdf_offset_x{}, sdf_offset_y{}, sdf_scale_x{}, sdf_scale_y{};
  std::optional<double> sdf_pivot_offset_x{}, sdf_pivot_offset_y{};
  std::optional<PatternPaintMapping> pattern_mapping{};
  std::optional<double> pattern_offset_x{}, pattern_offset_y{}, pattern_scale{}, pattern_rotation{};
  std::optional<DataGradientChannel> data_channel{};
  std::optional<double> data_low{}, data_high{};
#define VECTO_CURVATURE_NUMBER(S, M, LABEL, LOW, HIGH, SCALE) std::optional<double> curvature_##M{};
#define VECTO_CURVATURE_CHOICE(S, M, LABEL, TYPE) std::optional<TYPE> curvature_##M{};
#include "vecto/core/curvature_properties.inc"
#undef VECTO_CURVATURE_NUMBER
#undef VECTO_CURVATURE_CHOICE
  std::optional<CurvatureRampMapping> curvature_mapping{};
#define VECTO_THICKNESS_NUMBER(S, M, LABEL, LOW, HIGH) std::optional<double> thickness_##M{};
#include "vecto/core/thickness_properties.inc"
#undef VECTO_THICKNESS_NUMBER
  std::optional<MappingSpace> mapping_space{};
  std::optional<PathGradientMode> path_mode{};
  std::optional<bool> path_reverse{};
  std::optional<bool> path_enabled{};
  friend bool operator==(const MaterialProperties&, const MaterialProperties&) = default;
};

// Premultiplied, linear-working-space RGBA used by the normative CPU fixture
// evaluator and compositing handoff.
struct LinearRgba final {
  double red{};
  double green{};
  double blue{};
  double alpha{};
  friend bool operator==(const LinearRgba&, const LinearRgba&) = default;
};

// Prepared, straight-alpha interpolation coordinates shared by CPU/GPU point fields.
// Polar hues use the smallest occupied arc; neutral/transparent points have no hue.
[[nodiscard]] std::array<std::array<double, 4>, 16> freeform_gradient_coordinates(
    const FillMaterialIntent& material) noexcept;

struct MaterialSampleContext final {
  Point object_local{};
  Point world{};
  Rect object_bounds{};
  std::uint32_t member_index{};
  std::uint32_t member_count{1};
};

// One ramp color per complete generated member, independent of its contours or
// coordinates. Producers supply ordered, dense indices; a singleton uses t=0.
[[nodiscard]] LinearRgba sample_index_gradient(
    const std::vector<GradientStop>& stops, std::uint32_t index, std::uint32_t count,
    const GradientRampWindow& window = {}, IndexGradientSpacing spacing = IndexGradientSpacing::ends,
    bool reverse = false, GradientExtendMode extend = GradientExtendMode::pad,
    BlendColorSpace interpolation = BlendColorSpace::oklch, bool longest_hue_route = false) noexcept;

// The ramp color at `coordinate`, clamped to the ramp ends.
[[nodiscard]] LinearRgba sample_gradient_ramp(const std::vector<GradientStop>& stops, double coordinate,
    BlendColorSpace interpolation = BlendColorSpace::oklch, bool longest_hue_route = false) noexcept;

[[nodiscard]] std::string_view fill_material_type_name(FillMaterialType value) noexcept;
[[nodiscard]] FillMaterialType parse_fill_material_type(std::string_view value) noexcept;
[[nodiscard]] std::string_view mapping_space_name(MappingSpace value) noexcept;
[[nodiscard]] std::optional<MappingSpace> parse_mapping_space(std::string_view value) noexcept;
[[nodiscard]] std::string_view gradient_stop_interpolation_name(GradientStopInterpolation value) noexcept;
[[nodiscard]] std::optional<GradientStopInterpolation> parse_gradient_stop_interpolation(
    std::string_view value) noexcept;
[[nodiscard]] std::string_view gradient_extend_mode_name(GradientExtendMode value) noexcept;
[[nodiscard]] std::optional<GradientExtendMode> parse_gradient_extend_mode(
    std::string_view value) noexcept;
[[nodiscard]] std::string_view sdf_pivot_mode_name(SdfPivotMode value) noexcept;
[[nodiscard]] std::optional<SdfPivotMode> parse_sdf_pivot_mode(
    std::string_view value) noexcept;
[[nodiscard]] std::string_view pattern_paint_mapping_name(PatternPaintMapping value) noexcept;
[[nodiscard]] std::optional<PatternPaintMapping> parse_pattern_paint_mapping(std::string_view value) noexcept;
[[nodiscard]] std::string_view data_gradient_channel_name(DataGradientChannel value) noexcept;
[[nodiscard]] std::optional<DataGradientChannel> parse_data_gradient_channel(std::string_view value) noexcept;
[[nodiscard]] std::string_view sdf_scale_mode_name(SdfScaleMode value) noexcept;
[[nodiscard]] std::optional<SdfScaleMode> parse_sdf_scale_mode(
    std::string_view value) noexcept;
[[nodiscard]] std::string_view index_gradient_spacing_name(IndexGradientSpacing value) noexcept;
[[nodiscard]] std::optional<IndexGradientSpacing> parse_index_gradient_spacing(std::string_view value) noexcept;
[[nodiscard]] double apply_gradient_extend(double coordinate,
                                           GradientExtendMode mode) noexcept;
// The ramp position of a mapping coordinate under `window` (see GradientRampWindow).
[[nodiscard]] double apply_gradient_ramp_window(double coordinate, const GradientRampWindow& window,
                                                GradientExtendMode mode) noexcept;
[[nodiscard]] GradientRampWindow gradient_ramp_window(const FillMaterialIntent& material) noexcept;
[[nodiscard]] bool valid_fill_material(const FillMaterialIntent& value) noexcept;
[[nodiscard]] std::vector<GradientSample> reduce_gradient_samples(
    const std::vector<GradientSample>& samples, std::size_t requested_count);

// Applies ObjectBounds/World selection and the authored affine mapping. A zero
// ObjectBounds extent maps that axis to 0.5 and reports the fallback.
[[nodiscard]] Point material_coordinate(const FillMaterialIntent& material,
                                        const MaterialSampleContext& context,
                                        bool* used_zero_extent = nullptr) noexcept;
[[nodiscard]] double material_ramp_coordinate(const FillMaterialIntent& material,
                                              Point q) noexcept;
[[nodiscard]] LinearRgba sample_fill_material(const FillMaterialIntent& material,
                                              Point q, Color solid) noexcept;
// Samples a coordinate-free SDF fill from the non-negative inward distance to
// the evaluated fill boundary. Zero selects the start of the ramp; authored
// `distance` and farther select the end.
[[nodiscard]] LinearRgba sample_sdf_fill_material(
    const FillMaterialIntent& material, double inward_distance) noexcept;
// Samples a Curvature Fill from its final concave and convex lobes (Ramp Mapping:
// Influence reads the larger, Signed places concave left of a neutral midpoint).
[[nodiscard]] LinearRgba sample_curvature_fill_material(
    const FillMaterialIntent& material, double concave, double convex) noexcept;
[[nodiscard]] double curvature_ramp_coordinate(CurvatureRampMapping mapping, double concave, double convex) noexcept;
// Samples a Thickness Fill at one local thickness (Min..Max spans the ramp).
[[nodiscard]] LinearRgba sample_thickness_fill_material(
    const FillMaterialIntent& material, double thickness) noexcept;
// Samples a Data Gradient at one channel value; data_low..data_high spans the ramp.
[[nodiscard]] LinearRgba sample_data_fill_material(
    const FillMaterialIntent& material, double value) noexcept;
[[nodiscard]] LinearRgba sample_fill_material(const FillMaterialIntent& material,
                                              const MaterialSampleContext& context,
                                              Color solid,
                                              bool* used_zero_extent = nullptr) noexcept;

}  // namespace vecto::core
