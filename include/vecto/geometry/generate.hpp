#pragma once
#include "vecto/core/field_layer_evaluation.hpp"

#include "vecto/core/evaluator.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::geometry {

enum class GenerateRole : std::uint8_t { primary, secondary, tertiary };

// Where a point lies on its source path: between the anchors that end elements
// `from` and `to`, `t` along (1 = at `to`'s anchor). An anchor is {previous, own, 1}.
struct CurveSite final {
  std::size_t from{}, to{};
  double t{1.0};
};

struct GeneratePath final {
  GeneratePath() = default;
  GeneratePath(core::CanonicalPath path_value, GenerateRole role_value,
               std::optional<std::size_t> source = std::nullopt)
      : path(std::move(path_value)), role(role_value), source_index(source) {}

  core::CanonicalPath path;
  GenerateRole role{GenerateRole::primary};
  // Source-preserving operations retain the input path that authored each output.
  // This is disposable evaluation provenance used to preserve heterogeneous
  // source appearance; it never becomes document state.
  std::optional<std::size_t> source_index;
  // Bridge/Close Gaps' source-preserving output reports all contributing inputs
  // in source order. source_index is the leading member of the joined result.
  std::vector<std::size_t> source_indices;
  // Trim's stable output identity: the (repetition, contour) slot this path
  // came from, counted against GenerateResult::member_slots. Fully trimmed
  // slots keep their number, so index-based paint does not shift.
  std::optional<std::uint32_t> member_slot;
};

struct GenerateResult final {
  std::vector<GeneratePath> paths;
  bool overflow{};
  // Some operations, notably a collapsed Trim range, intentionally produce no
  // paths. Evaluators must not mistake that for a failed operation and reveal
  // the bypass source.
  bool valid_empty{};
  std::uint32_t member_slots{};
  std::optional<std::string> warning{};
};

struct TrimRangeParameters final {
  double start{};
  double end{1.0};
  double offset{};
  double field_extent{1.0};
};

struct ExtendCurveBending final {
  double start{}, end{};
  bool valid{};
};

// Compact, modifier-local bending estimates from one upstream timeline sample.
// Source occurrence identity is resolved by the evaluator, before contour matching.
struct ExtendCurveSample final {
  std::size_t source_index{};
  std::vector<ExtendCurveBending> contours;
  double weight{1.0};
};

[[nodiscard]] std::vector<ExtendCurveBending> sample_extend_bending(
    const core::CanonicalPath& path, double distance, core::EvaluationQuality quality);

struct GenerateEvaluationContext final {
  core::EvaluationQuality quality{core::EvaluationQuality::preview};
  // Elements of an input path its modifier's Input leaves unchanged (Rounding keeps those corners).
  std::function<bool(const core::CanonicalPath&, std::size_t)> input_held;
  std::span<const ExtendCurveSample> extend_samples;
  double time_seconds{};
  // The point is the contour's authored start in modifier-local space. The
  // indices are contour identity, repetition ordinal and repetition count.
  // The evaluator combines repetitions with whole input curve membership;
  // contours within a repeated curve do not become separate Index Field members.
  std::function<TrimRangeParameters(core::Point, std::uint32_t, std::uint32_t,
                                   std::uint32_t, TrimRangeParameters)>
      trim_parameters;
  // Spatial/component-only stacks can reuse their samples across repetitions.
  bool trim_fields_per_repetition{};
  // Iterations uses the incoming member; Count uses the prospective iteration
  // population. Other Trim controls use the final, pre-filter repetition order.
  std::function<double(std::string_view, double, core::Point, std::uint32_t,
                       std::uint32_t, std::uint32_t)> trim_value;
  // Returns the composed scalar for one explicitly targeted property at a
  // modifier-local sample point. Missing targets evaluate as full influence.
  std::function<double(std::string_view, core::Point, std::uint32_t)>
      parameter_influence;
  // Component-aware consumers supply exact source identity, never a spatial lookup.
  std::function<double(std::string_view, core::Point, std::uint32_t,
                       const core::CanonicalPath&, std::size_t)> component_influence;
  std::function<core::FieldLayerResult(std::string_view, double, core::Point, std::uint32_t)> parameter_value;
  std::function<double(std::string_view, double)> maximum_value;
  std::function<core::FieldLayerResult(std::string_view, double, core::Point, std::uint32_t,
                                       const core::CanonicalPath&, std::size_t)> component_value;
  core::AffineTransform host_to_document;
  // Weld still clusters anchors across the complete candidate set. Graph callers
  // retain source path boundaries/fill rules after that collective operation.
  bool preserve_weld_sources{};
  // Keep unjoined source contours grouped and report contributors to each join.
  // Endpoint candidates and pairing remain the native collective operation.
  bool preserve_join_sources{};
  // Per Point detail of the Field layers (FieldPointDetail). Smooth splits Path Offset and
  // Extrude edges where their Fields vary; Fast reads them only at the flattened points.
  bool fast_field_detail{};
  // A targeted Field reads source element membership (Selection Set Fields), so
  // points between two anchors blend both anchors' samples.
  bool fields_read_components{};
  double value(std::string_view property, double base, core::Point point, std::uint32_t index,
               double neutral = 0.0) const {
    const auto sampled = parameter_value ? parameter_value(property, base, point, index)
        : core::FieldLayerResult{base, parameter_influence ? parameter_influence(property, point, index) : 1.0};
    return neutral + (sampled.value - neutral) * std::clamp(sampled.mask, 0.0, 1.0);
  }
  // value() at `site` of source `path`, so Selection Set Fields read its anchors'
  // membership, blended along the segment like deformers do. Equals
  // for_component(path, element).value(...) at an anchor, without copying the context.
  double value(std::string_view property, double base, core::Point point, std::uint32_t index,
               const core::CanonicalPath& path, CurveSite site, double neutral = 0.0) const {
    auto sampled = component_sample(property, base, point, index, path, site.t >= 1.0 ? site.to : site.from);
    if (fields_read_components && site.from != site.to && site.t > 0.0 && site.t < 1.0) {
      const auto end = component_sample(property, base, point, index, path, site.to);
      sampled.value = std::lerp(sampled.value, end.value, site.t);
      sampled.mask = std::lerp(sampled.mask, end.mask, site.t);
    }
    return neutral + (sampled.value - neutral) * std::clamp(sampled.mask, 0.0, 1.0);
  }
  double value(std::string_view property, double base, core::Point point, std::uint32_t index,
               const core::CanonicalPath& path, std::size_t element, double neutral = 0.0) const {
    return value(property, base, point, index, path, CurveSite{element, element}, neutral);
  }
  [[nodiscard]] core::FieldLayerResult component_sample(std::string_view property, double base, core::Point point,
      std::uint32_t index, const core::CanonicalPath& path, std::size_t element) const {
    if (component_value) return component_value(property, base, point, index, path, element);
    if (parameter_value) return parameter_value(property, base, point, index);
    return {base, component_influence ? component_influence(property, point, index, path, element)
                  : parameter_influence ? parameter_influence(property, point, index) : 1.0};
  }
  [[nodiscard]] GenerateEvaluationContext for_component(
      const core::CanonicalPath& path, std::size_t element) const {
    auto result = *this;
    if (component_influence) result.parameter_influence =
        [sample = component_influence, &path, element](std::string_view property,
            core::Point point, std::uint32_t index) { return sample(property, point, index, path, element); };
    if (component_value) result.parameter_value =
        [sample = component_value, &path, element](std::string_view property, double base,
            core::Point point, std::uint32_t index) { return sample(property, base, point, index, path, element); };
    return result;
  }
};

// Evaluates contour-local Generate operations. Grid Split uses boolean
// composition in the evaluator; SDF Blend uses the focused aggregate evaluator
// below so its sampled distance field can fuse complete silhouettes.
[[nodiscard]] GenerateResult evaluate_generate(
    const std::vector<core::CanonicalPath>& input,
    const core::GenerateModifierIntent& intent,
    std::size_t max_output_segments = 100'000,
    const GenerateEvaluationContext& context = {});

struct SdfBlendInput final {
  core::CanonicalPath path;
  // Equal IDs are hard-unioned before distinct logical sources enter the
  // smooth minimum. IDs are disposable evaluation identities, not document IDs.
  std::uint64_t logical_source{};
};

// The convenience overload treats every path as one distinct logical source;
// contours within a path retain its canonical fill-rule semantics.
[[nodiscard]] GenerateResult evaluate_sdf_blend(
    const std::vector<core::CanonicalPath>& input,
    const core::GenerateModifierIntent& intent,
    std::size_t max_output_segments = 100'000,
    const GenerateEvaluationContext& context = {});

[[nodiscard]] GenerateResult evaluate_sdf_blend(
    const std::vector<SdfBlendInput>& input,
    const core::GenerateModifierIntent& intent,
    std::size_t max_output_segments = 100'000,
    const GenerateEvaluationContext& context = {});

// Builds one deterministic, degree-bounded nearest-neighbour graph from
// adaptive samples of every input curve plus optional generator-local points.
using ConnectNearestPointEffect =
    std::function<bool(std::vector<core::Point>&)>;

[[nodiscard]] GenerateResult evaluate_connect_nearest(
    const std::vector<core::CanonicalPath>& paths,
    std::span<const core::Point> points,
    const core::GenerateModifierIntent& intent,
    std::size_t max_output_segments = 100'000,
    const ConnectNearestPointEffect& point_effect = {});

[[nodiscard]] std::vector<core::CanonicalPath> make_grid_cells(
    const core::GenerateModifierIntent& intent);

[[nodiscard]] core::CanonicalPath transform_grid_piece(
    const core::CanonicalPath& path, const core::GenerateModifierIntent& intent,
    std::uint32_t cell_index);

[[nodiscard]] std::vector<core::CanonicalPath> clip_open_path_to_rect(
    const core::CanonicalPath& path, core::Rect rect);

}  // namespace vecto::geometry
