#include "generate_field_sampling.hpp"

#include "vecto/core/document.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/growth_intent.hpp"
#include "vecto/core/modifier_field_targets.hpp"
#include "vecto/core/primitive_field_targets.hpp"
#include "vecto/core/rect_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>

namespace vecto::core {
namespace {

// Drawn segments, as the Generate evaluator budgets them.
std::size_t drawn_segments(const CanonicalPath& path) {
  return static_cast<std::size_t>(std::ranges::count_if(path.elements, [](const PathElement& element) {
    return element.verb != PathVerb::move && element.verb != PathVerb::close;
  }));
}

}  // namespace

GenerateFieldSampling::GenerateFieldSampling(const GenerateModifierIntent& generate,
    const std::vector<CanonicalPath>& paths, std::vector<FieldSampleIndex> members, Point whole_object)
    : generate_(generate), inputs_(paths), paths_(&paths), members_(std::move(members)), whole_object_(whole_object) {}

FieldSampleIndex GenerateFieldSampling::member_at(std::uint32_t index) const noexcept {
  // Cross Cut, Vertex Bevel and Bezier Handles number their values per input curve.
  const bool per_input = generate_.kind == GenerateModifierKind::cross_cut ||
      generate_.kind == GenerateModifierKind::vertex_bevel || generate_.kind == GenerateModifierKind::bezier_handles;
  return per_input && index < members_.size() ? members_[index] : member_;
}

SelectionSample GenerateFieldSampling::site(const CanonicalPath* path, std::size_t element) const noexcept {
  // Whole Object layers read once at the center of the whole input (field_point_modes.hpp).
  SelectionSample sample{path, element};
  sample.whole_object = whole_object_;
  return sample;
}

bool GenerateFieldSampling::has_target(std::string_view property) const {
  return std::ranges::find(*samplers_, property, &TargetSampler::first) != samplers_->end();
}

bool GenerateFieldSampling::bind(const EvalContext& eval, const Document& document,
                                 const AffineTransform& world_to_local, geometry::GenerateEvaluationContext& context) {
  context_ = &context;
  // A modifier is Fast when any of its Per Point layers is (Path Offset and Extrude).
  context.fast_field_detail = std::ranges::any_of(generate_.field_assignments, [](const FieldAssignment& layer) {
    return layer.kind == FieldLayerKind::source && layer.point_detail == FieldPointDetail::fast &&
        (layer.point_sampling == FieldPointSampling::automatic || layer.point_sampling == FieldPointSampling::per_point);
  });
  for (const auto& target : generate_field_targets(generate_)) {
    const auto property = target.property;
    auto vector = field_vector_component(property);
    auto targeted = field_layers_for_target(generate_.field_assignments, vector ? vector->property : property);
    for (const auto& assignment : targeted) {
      const auto* field = document.find_field(assignment.field_id);
      // Repeat Iteration Index Fields are uniform over one input and keep collective evaluation.
      index_fields_ |= field && field->enabled && ((field->kind == FieldKind::index &&
          field->index_population == IndexFieldPopulation::element) || field->kind == FieldKind::time ||
          field->kind == FieldKind::sound);
    }
    if (targeted.empty()) continue;
    auto sampler = prepare_field_stack_sampler(eval, document, world_to_local, targeted);
    if (!sampler) {
      samplers_->clear();
      return false;
    }
    visit_generate_field_parameters(generate_, generate_, [&](auto id, auto, const auto&, auto base, auto, auto, auto) {
      sampler.bind_vector_component(id, double(base));
    });
    if (generate_.kind == GenerateModifierKind::grid_split)
      sampler.bind_vector_component(kGridRandomOffsetX, generate_.random_offset.x);
    context.fields_read_components |= sampler.depends_on_components;
    samplers_->emplace_back(std::string(property), std::move(sampler));
  }
  if (samplers_->empty()) return true;
  const auto samplers = samplers_;
  context.maximum_value = [samplers](std::string_view property, double base) {
    const auto found = std::ranges::find(*samplers, property, &TargetSampler::first);
    return found == samplers->end() ? base : found->second.value_bounds(base, property).second;
  };
  context.parameter_value = [samplers, this](std::string_view property, double base, Point point, std::uint32_t index) {
    const auto found = std::ranges::find(*samplers, property, &TargetSampler::first);
    return found == samplers->end() ? FieldLayerResult{base}
        : found->second.evaluate(base, point, index, site(), member_at(index), property);
  };
  context.component_value = [samplers, this](std::string_view property, double base, Point point, std::uint32_t index,
                                             const CanonicalPath& path, std::size_t element) {
    const auto found = std::ranges::find(*samplers, property, &TargetSampler::first);
    return found == samplers->end() ? FieldLayerResult{base}
        : found->second.evaluate(base, point, index, site(&path, element), member_at(index), property);
  };
  context.parameter_influence = [samplers, this](std::string_view property, Point point, std::uint32_t index) {
    const auto found = std::ranges::find(*samplers, property, &TargetSampler::first);
    return found == samplers->end() ? 1.0 : found->second(point, index, site(), member_at(index));
  };
  context.component_influence = [samplers, this](std::string_view property, Point point, std::uint32_t index,
                                                 const CanonicalPath& path, std::size_t element) {
    const auto found = std::ranges::find(*samplers, property, &TargetSampler::first);
    return found == samplers->end() ? 1.0 : found->second(point, index, site(&path, element), member_at(index));
  };
  if (generate_.kind == GenerateModifierKind::trim) bind_trim(context);
  return true;
}

void GenerateFieldSampling::bind_trim(geometry::GenerateEvaluationContext& context) {
  context.trim_fields_per_repetition = index_fields_;
  const auto trim_field = [samplers = samplers_, this](std::string_view property, double base, Point point,
                                                        std::uint32_t index, std::uint32_t repetition,
                                                        std::uint32_t repetitions) {
    const FieldSampleIndex member{member_.index * repetitions + repetition, member_.count * repetitions};
    auto sample = site();
    std::uint32_t contour{};
    for (const auto& path : *paths_)
      for (std::size_t element = 0; element < path.elements.size(); ++element)
        if (path.elements[element].verb == PathVerb::move && contour++ == index) sample = site(&path, element);
    const auto found = std::ranges::find(*samplers, property, &TargetSampler::first);
    return found == samplers->end() ? FieldLayerResult{base} : found->second.evaluate(base, point, index, sample, member);
  };
  context.trim_value = [trim_field](std::string_view property, double base, Point point, std::uint32_t index,
                                    std::uint32_t repetition, std::uint32_t repetitions) {
    return trim_field(property, base, point, index, repetition, repetitions).weighted();
  };
  context.trim_parameters = [trim_field](Point point, std::uint32_t index, std::uint32_t repetition,
                                         std::uint32_t repetitions, geometry::TrimRangeParameters authored) {
    const auto influence = [&](std::string_view property, double base) {
      return trim_field(property, base, point, index, repetition, repetitions);
    };
    auto result = authored;
    const auto start = influence(kTrimStart, authored.start);
    const auto offset = influence(kTrimOffset, authored.offset);
    result.start = start.value + (authored.field_extent - start.value) * (1.0 - start.mask_weight());
    result.end = influence(kTrimEnd, authored.end).weighted();
    result.offset = offset.value + authored.field_extent * (1.0 - offset.mask_weight());
    return result;
  };
}

GenerateModifierIntent GenerateFieldSampling::sampled_intent(Point point) const {
  GenerateModifierIntent operation_intent = generate_;
  // Growth samples each eligible parameter at nodes/agents/cells, once only.
  if (is_growth_kind(generate_.kind) || generate_.kind == GenerateModifierKind::edge_highlight || !context_)
    return operation_intent;
  const auto target_value = [&](std::string_view property, double base) {
    if (!has_target(property)) return std::optional<double>{};
    return std::optional<double>{context_->value(property, base, point, 0)};
  };
  const auto scale = [&](std::string_view property, double& value, double minimum = -1.0e9) {
    if (const auto sampled = target_value(property, value)) value = std::clamp(*sampled, minimum, 1.0e9);
  };
  if (generate_.kind == GenerateModifierKind::trim) return operation_intent;
  // Path Offset, Path Outline, Extrude, Resampler, Subdivide, Segmentize,
  // Weld, Bridge, Close Gaps, Flow Trails, Delaunay, Extend, Rounding and
  // Grid Split's random transforms sample locally through the context
  // instead of scaling twice; SDF Blend samples over its lattice.
  scale(kSymmetryAngle, operation_intent.symmetry_angle);
  if (const auto influence = target_value(kTriangulateTargetCount, operation_intent.target_triangles))
    operation_intent.target_triangles = std::max<std::uint32_t>(1,
        static_cast<std::uint32_t>(std::lround(std::clamp(*influence, 1.0, 100000.0))));
  if (generate_.kind != GenerateModifierKind::flow_trails)
    visit_generate_field_parameters(operation_intent, generate_,
        [&](auto property, auto, auto& value, auto base, double low, double high, auto) {
      // Nested topology samples these at stable candidate-cell centers, and
      // random transforms at each cell's center.
      if (property == kGridDetail || property == kGridSplitBias || property == kGridSplitProgress ||
          property == kGridRandomOffsetY || property == kGridRandomScaleBias) return;
      if (const auto sampled = target_value(property, static_cast<double>(base)))
        assign_modifier_field_value(value, *sampled, low, high);
    });
  return operation_intent;
}

bool GenerateFieldSampling::per_curve() const noexcept {
  using K = GenerateModifierKind;
  const auto kind = generate_.kind;
  // Path-level kinds dispatch their own inputs (generate_path_dispatch.hpp).
  const bool path_dispatch_kind = kind == K::maze || kind == K::sdf_blend || is_growth_kind(kind) ||
      kind == K::connect_nearest || kind == K::grid_split;
  return index_fields_ && !path_dispatch_kind && kind != K::bridge && kind != K::weld && kind != K::close_gaps &&
      kind != K::convex_hull && kind != K::delaunay && kind != K::cross_cut && kind != K::vertex_bevel &&
      kind != K::bezier_handles;
}

GenerateModifierIntent GenerateFieldSampling::scope(std::size_t index, const std::vector<CanonicalPath>& paths) {
  if (index < members_.size()) member_ = members_[index];
  paths_ = &paths;
  if (paths.empty()) return sampled_intent(whole_object_);
  auto bounds = paths.front().bounds;
  for (std::size_t path = 1; path < paths.size(); ++path) bounds = united(bounds, paths[path].bounds);
  return sampled_intent({bounds.x + bounds.width * 0.5, bounds.y + bounds.height * 0.5});
}

void GenerateFieldSampling::unscope() noexcept {
  paths_ = &inputs_;
}

geometry::GenerateResult GenerateFieldSampling::evaluate_per_curve(
    std::span<const geometry::ExtendCurveSample> extend_samples, std::size_t budget) {
  geometry::GenerateResult generated;
  std::vector<CanonicalPath> member_paths;
  std::size_t used{};
  for (std::size_t index = 0; index < inputs_.size(); ++index) {
    member_paths = {inputs_[index]};
    const auto member_intent = scope(index, member_paths);
    auto member_context = *context_;
    std::vector<geometry::ExtendCurveSample> member_samples;
    for (auto sample : extend_samples) {
      if (sample.source_index != index) continue;
      sample.source_index = 0;
      member_samples.push_back(std::move(sample));
    }
    member_context.extend_samples = member_samples;
    auto part = geometry::evaluate_generate(member_paths, member_intent, budget - used, member_context);
    if (part.warning) generated.warning = std::move(part.warning);
    if (part.overflow) {
      generated.overflow = true;
      break;
    }
    generated.valid_empty |= part.valid_empty;
    for (auto& path : part.paths) {
      used += drawn_segments(path.path);
      path.source_index = index;
      if (path.member_slot) *path.member_slot += generated.member_slots;
      generated.paths.push_back(std::move(path));
    }
    generated.member_slots += part.member_slots;
  }
  unscope();
  return generated;
}

}  // namespace vecto::core
