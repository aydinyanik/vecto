#pragma once
#include "vecto/core/field_layer_evaluation.hpp"
#include "vecto/core/evaluated_color_range.hpp"
#include "vecto/core/field_parameter_targets.hpp"

#include "cloner_placement_evaluator.hpp"
#include "optical_flow_field_sampler.hpp"
#include "vecto/core/appearance_probe.hpp"
#include "vecto/core/spatial.hpp"

#include "vecto/core/eval_context.hpp"
#include <functional>
#include <mutex>
#include <utility>

namespace vecto::core {

struct DrawItem;
class PreparedCurvatureField;
struct PreparedGrowthField;

// Shared conservative identity test for CPU samples and GPU Field admission.
[[nodiscard]] bool identity_field_remap(const std::vector<SplineProfilePoint>& profile) noexcept;

struct EffectorOccurrence final {
  std::uint32_t occurrence_index{};
  std::uint32_t source_index{};
  AffineTransform transform;
  double opacity{1.0};
  double hue{};
  double saturation{};
  double lightness{};
  double value{1.0};
  Color color{255,255,255,255};
  // Frames this member lags behind its source (Cloner sources only).
  double time_offset{};
  // Places this member moves in its generator's paint order.
  double draw_order{};
  // Position Z, Rotation X/Y and Scale Z on top of `transform` (inside a 3D Layer).
  SpatialTransformIntent depth{};
  // The member's stable random identity (point ID or ordinal), as the Effectors read it.
  std::uint32_t random_index{};
};

struct EffectorEvaluationResult final {
  bool complete{};
  std::vector<EffectorOccurrence> occurrences;
  std::optional<std::string> warning;
};

struct SelectionSample final {
  const CanonicalPath* path{};
  std::size_t element{};
  const Uuid* owner{};
  std::span<const ComponentResourceIntent> components{};
  std::uint32_t occurrence{};
  std::span<const SelectionSetRef> instance_selections{};
  std::optional<TextSourceRange> text_range{};
  // Current sample site in artboard-local document units. Rest-space callers
  // explicitly supply their stored rest site; no camera projection is involved.
  std::optional<SpatialPoint> spatial_position{};
  const struct ParticleFieldSample* particle{};
  // Owner-local read sites of Whole Object and Per Object layers (FieldPointSampling).
  // Whole Object reads the owner's origin unless the owner names its input center;
  // Per Object reads the sample point unless the caller names the object's center.
  Point whole_object{};
  std::optional<Point> object{};
  const struct AutomataSnapshot* automata{};
};
// Ordered curve elements / generator members, independent of contour, vertex,
// spatial-sample and stable Random Field identities.
struct FieldSampleIndex final {
  std::uint32_t index{};
  std::uint32_t count{1};
};
[[nodiscard]] FieldSampleIndex field_sample_index(
    const DrawItem& item, std::size_t ordinal, std::size_t count) noexcept;

// Fields whose value at a point FX parameter shaders compute themselves (ProceduralGpuSource).
[[nodiscard]] constexpr bool field_procedural_gpu_kind(FieldKind kind) noexcept {
  return kind == FieldKind::noise || kind == FieldKind::linear || kind == FieldKind::radial ||
      kind == FieldKind::ellipse || kind == FieldKind::rectangle;
}
class PreparedObjectField;
class PreparedPathField;
// A Time Field's value at `seconds`, for consumers without a member population.
[[nodiscard]] double field_time_value(const TimeFieldSettings&, double seconds) noexcept;

struct FieldStackSampler : std::function<double(Point, std::uint32_t, SelectionSample, FieldSampleIndex)> {
  using Base = std::function<double(Point, std::uint32_t, SelectionSample, FieldSampleIndex)>;
  using function::function;
  std::function<FieldLayerResult(double, Point, std::uint32_t, SelectionSample, FieldSampleIndex, std::string_view)> layers;
  std::function<TypedFieldLayerResult<Point>(Point, Point, std::uint32_t, SelectionSample, FieldSampleIndex, std::string_view)> vectors;
  std::function<TypedFieldLayerResult<Color>(Color, Point, std::uint32_t, SelectionSample, FieldSampleIndex, std::string_view)> colors;
  bool has_values{};
  bool has_vector_values{}, has_color_values{};
  bool depends_on_components{true};
  // A fixed random/member index gives the same result at every curve sample.
  bool constant_per_member{};
  bool parallel_samples{};
  std::size_t history_sample_work{};
  std::size_t sample_work{}; // Includes nested parameter inputs and historical samples.
  std::shared_ptr<const std::vector<EvaluatedColorRangeLayer>> color_range;
  // Per assignment (current frame only): the prepared Object Field of each Object source.
  std::vector<std::shared_ptr<const PreparedObjectField>> object_fields;
  // Per assignment (current frame only): an Optical Flow source with an identity Remap,
  // which FX parameters can evaluate per pixel on the GPU; null otherwise.
  struct OpticalFlowGpuSource final { PreparedOpticalFlowField field; bool invert{}; };
  std::vector<std::shared_ptr<const OpticalFlowGpuSource>> optical_flows;
  struct CurvatureGpuSource final { std::shared_ptr<const PreparedCurvatureField> field; bool invert{}; };
  std::vector<std::shared_ptr<const CurvatureGpuSource>> curvatures;
  // Per assignment: a Growth Field, read per pixel on the GPU; null otherwise.
  struct GrowthGpuSource final { std::shared_ptr<const PreparedGrowthField> field; bool invert{}; };
  std::vector<std::shared_ptr<const GrowthGpuSource>> growths;
  // Per assignment (current frame only): a Noise, Linear, Radial, Ellipse, Rectangle or Path
  // curve data source as its authored signal in the owner's coordinates, which FX parameters evaluate
  // per pixel on the GPU; null otherwise.
  struct ProceduralGpuSource final {
    FieldKind kind{FieldKind::noise}; Point size;  // the Field's size (local_field)
    ScalarNoiseSettings noise; AffineTransform owner_to_field;  // Noise: to its noise domain
    std::vector<SplineProfilePoint> remap; bool invert{};  // the Field's; empty for the identity
    // Path: its curve data, flattened for the GPU on first use. A curve too large for the
    // GPU reads null and keeps the CPU map.
    std::shared_ptr<const EvaluatedPathFieldProgram> path_program() const;
    std::shared_ptr<const PreparedPathField> path{};
    std::shared_ptr<std::once_flag> path_once{};
    std::shared_ptr<std::shared_ptr<const EvaluatedPathFieldProgram>> path_result{};
    // The parameters this source's own Field layers drive, with their authored values.
    struct ParameterInput final { FieldParameterSpec spec; double base{}; };
    std::vector<ParameterInput> inputs{};
    std::shared_ptr<const FieldStackSampler> parameters{};
  };
  std::vector<std::shared_ptr<const ProceduralGpuSource>> procedurals;
  Point raster_density{}; // Source pixels crossed by one owner-space unit on each axis.
  std::string spatial_warning; // Empty iff all current/history sources support XYZ queries.
  std::function<double(double)> maximum_value;
  std::function<double(double)> minimum_value;
  std::function<std::pair<double, double>(double, std::string_view)> component_bounds;
  // Separate access to the layers of a single-frame stack (no Echo history), for FX
  // passes that substitute their Repeat Iteration (fx_pass_fields.hpp).
  struct PassAccess final {
    bool separable{};  // single-frame: sources can be sampled separately below
    std::vector<FieldAssignment> layers;
    std::vector<bool> iteration_sources;  // top-level layers reading Repeat Iteration
    bool nested_iteration{};              // a nested parameter stack reads it: not separable
    std::function<std::optional<FieldSourceSample>(std::size_t layer, Point point)> sample;
    std::function<std::optional<FieldSourceSample>(std::size_t layer, FieldSampleIndex pass)> iteration;
  };
  std::shared_ptr<const PassAccess> pass_access;
  // Immutable historical sources for consumers sampling each assignment at a
  // different world point. The shared programs retain their prepared frame.
  struct SourceAccess final {
    std::shared_ptr<const std::vector<FieldLayerProgram>> programs;
    std::function<std::optional<FieldSourceSample>(std::size_t age, std::size_t layer, Point)> sample;
  } source_access;
  struct VectorBase { ResolvedFieldVectorTarget target; Point value; };
  std::vector<VectorBase> vector_bases;
  void bind_vector_component(std::string_view property, double value) {
    if (!has_vector_values) return;
    auto target = field_vector_component(property);
    if (!target) return;
    auto found = std::ranges::find_if(vector_bases, [&](const auto& entry) {return entry.target.property==target->property;});
    if (found == vector_bases.end()) { vector_bases.push_back({*target, {}}); found = std::prev(vector_bases.end()); }
    (property == target->x ? found->value.x : found->value.y) = value;
  }
  std::pair<double, double> value_bounds(double base, std::string_view property) const {
    if (component_bounds) return component_bounds(base, property);
    return {minimum_value ? minimum_value(base) : base, maximum_value ? maximum_value(base) : base};
  }
  FieldLayerResult evaluate(double base, Point point, std::uint32_t index = 0,
                             SelectionSample sample = {}, FieldSampleIndex member = {}, std::string_view target = {}) const {
    if (has_vector_values && vectors) for (const auto& vector : vector_bases) {
      const bool y = vector.target.y == target;
      if (!y && vector.target.x != target) continue;
      auto input = vector.value; (y ? input.y : input.x) = base;
      const auto value = vectors(input, point, index, sample, member, vector.target.property);
      return {y ? value.value.y : value.value.x, y ? value.mask_y : value.mask,
          value.has_value, y ? value.has_mask_y : value.has_mask, y ? value.unbounded_mask_y : value.unbounded_mask};
    }
    return layers ? layers(base, point, index, sample, member, target) : FieldLayerResult{base};
  }
  double operator()(Point point, std::uint32_t index, SelectionSample sample = {},
                    FieldSampleIndex member = {}) const {
    return function::operator()(point, index, sample, member);
  }
};
// Fields read the frame, Echo history, audio, images and Point Fields of `eval`.
// A Noise source's whole signal, clamp01(Remap(Invert((noise + 1) / 2))), as one signed
// noise Remap; none when its own Remap and the Field Remap are both non-identity
// (effect_field_raster.cpp).
[[nodiscard]] std::optional<ScalarNoiseSettings> noise_field_signal(const FieldStackSampler::ProceduralGpuSource& source);
[[nodiscard]] FieldStackSampler prepare_field_stack_sampler(const EvalContext& eval,
    const Document& document, AffineTransform owner_inverse,
    const std::vector<FieldAssignment>& assignments, bool snapshot = false);
// The mapping that places Field `field` with the innermost of `placements` whose source holds it,
// or nullopt when the Field is outside every Instance source (it stays where it is authored).
[[nodiscard]] std::optional<AffineTransform> instance_field_placement(const Document& document,
    const InstancePlacements* placements, const Uuid& field);
[[nodiscard]] std::pair<std::uint32_t, std::uint32_t> field_raster_size(
    const FieldStackSampler& sampler, Rect bounds, EvaluationQuality quality);

using GeneratorSourceSelector =
    std::function<std::uint32_t(std::uint32_t, std::uint32_t)>;
using GeneratorMemberAnchorResolver = std::function<Point(
    std::uint32_t, std::uint32_t, GeneratedMemberAnchor)>;
struct GeneratorEffectorContext final {
  std::span<const EffectorAssignment> assignments;
  std::span<const ComponentResourceIntent> components;
  std::int32_t population_seed{};
  GeneratorSourceSelector source_selector;
  GeneratorMemberAnchorResolver member_anchor{};
  std::span<const PointCloudPoint> attributes{};
  Uuid owner{};
  std::span<const TextSourceRange> text_ranges{};
  std::shared_ptr<const DistributionLayout> layout{};
  // Solved populations permit color/opacity only: neither transforms, source
  // switching, density nor Delete can replace the simulation's live population.
  bool appearance_only{};
  std::span<const std::uint32_t> stable_members{};
  std::uint32_t stable_member_count{};
  // One immutable XYZ site per placement, in artboard-local document units.
  // Empty retains planar behavior. Random IDs and stable members remain separate.
  std::span<const SpatialPoint> spatial_positions{};
  // Particle consumers keep simulating when an assigned Field is unavailable;
  // the entire affected Effector assignment is disabled with a diagnostic.
  bool disable_invalid_assignments{};
  std::shared_ptr<const AutomataSnapshot> automata{};
  // Starting depth per placement (ClonerPlacementResult::depths); empty is no depth.
  std::span<const SpatialTransformIntent> depths{};
};

[[nodiscard]] EffectorEvaluationResult evaluate_generator_effectors(const EvalContext& eval,
    const Document& document, const GeneratorEffectorContext& context,
    AffineTransform owner_inverse, std::span<const AffineTransform> placements,
    std::span<const std::uint32_t> random_indices, std::uint32_t source_count, const AppearanceProbeResolver& probe = {}, double time_seconds = 0.0, const SoundAudioResolver& audio = {});

[[nodiscard]] EffectorEvaluationResult evaluate_cloner_effectors(const EvalContext& eval,
    const Document& document, const GenerateModifierIntent& cloner,
    AffineTransform cloner_inverse, std::span<const AffineTransform> placements,
    std::span<const std::uint32_t> random_indices, std::uint32_t source_count,
    GeneratorMemberAnchorResolver member_anchor = {}, std::span<const PointCloudPoint> attributes = {}, const AppearanceProbeResolver& probe = {}, double time_seconds = 0.0, const SoundAudioResolver& audio = {}, std::shared_ptr<const DistributionLayout> layout = {}, std::shared_ptr<const AutomataSnapshot> automata = {},
    std::span<const SpatialTransformIntent> depths = {});

[[nodiscard]] Point resolve_generated_member_anchor(
    Rect bounds, std::optional<double> baseline,
    GeneratedMemberAnchor anchor) noexcept;

[[nodiscard]] Color point_display_color(Color base,const PointCloudPoint& point);
// Images and Paint layers take an Effector's opacity on their own composite scope, not their paint.
[[nodiscard]] bool composites_effector_opacity(const DrawItem& item) noexcept;
void apply_effector_appearance(DrawItem& item,
                               const EffectorOccurrence& occurrence);
// Clone Info values (shader-graph.md 5.3) of one shown member: `member` of `count` shown
// clones. `inner` is a nested Cloner's clone the member's item already carries.
[[nodiscard]] CloneShading clone_shading(const EffectorOccurrence& occurrence, std::uint32_t member,
                                         std::uint32_t count, const CloneShading* inner);

}  // namespace vecto::core
