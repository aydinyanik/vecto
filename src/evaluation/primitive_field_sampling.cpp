#include "primitive_field_sampling.hpp"
#include "effector_field_evaluator.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/primitive_field_targets.hpp"

#include <algorithm>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>

namespace vecto::core {
namespace {

using PointSamplers = std::vector<std::pair<std::string, FieldStackSampler>>;

// Whole-object targets read the animation-sampled base and write the copy in target
// order. A target with any Per Point source layer keeps its sampler for the geometry;
// its Whole Object layers still read the origin there. The shape is Smooth unless a
// Per Point layer is set to Fast.
template <class Intent, class Read, class Write, class Default>
PrimitiveFieldSampling sample_fields(const EvalContext& eval, const Document& document, Intent& sampled,
    AffineTransform world, const std::vector<PrimitiveFieldTarget>& targets, Read read, Write write,
    Default default_per_point) {
  PrimitiveFieldSampling result;
  if (sampled.field_assignments.empty()) return result;
  const Intent base = sampled;
  const auto failed = [&] {
    sampled = base;
    return PrimitiveFieldSampling{{}, EvaluationWarning{base.id, "Shape Field stack could not be prepared; source is shown", false}};
  };
  const auto world_inverse = inverse(world);
  if (!world_inverse) return failed();
  auto samplers = std::make_shared<PointSamplers>();
  auto points = std::make_shared<PrimitivePointFields>();
  for (const auto& target : targets) {
    auto layers = field_layers_for_target(base.field_assignments, target.property);
    if (layers.empty()) continue;
    bool per_point = false;
    for (auto& layer : layers) {
      const bool point = target.per_point && layer.kind == FieldLayerKind::source &&
          (layer.point_sampling == FieldPointSampling::per_point ||
           (layer.point_sampling == FieldPointSampling::automatic && default_per_point(target.property)));
      layer.point_sampling = point ? FieldPointSampling::per_point : FieldPointSampling::whole_object;
      per_point |= point;
      // One Fast Per Point layer keeps the whole shape at constant cost.
      if (point && layer.point_detail == FieldPointDetail::fast) points->smooth = false;
    }
    auto sampler = prepare_field_stack_sampler(eval, document, *world_inverse, layers);
    if (!sampler) return failed();
    const double authored = read(base, target.property);
    if (!per_point) {
      write(sampled, target.property, sampler.evaluate(authored, {}, 0, {}, {}, target.property).weighted());
      continue;
    }
    if constexpr (std::is_same_v<Intent, PrimitiveIntent>)
      if (const auto slot = primitive_field_slot(target.property)) points->targets.push_back({*slot, authored});
    points->properties.emplace_back(target.property);
    samplers->emplace_back(std::string(target.property), std::move(sampler));
  }
  if (samplers->empty()) return result;
  points->value = [samplers](std::string_view property, double authored, Point at) {
    const auto found = std::ranges::find(*samplers, property, &PointSamplers::value_type::first);
    return found == samplers->end() ? authored : found->second.evaluate(authored, at, 0, {}, {}, property).weighted();
  };
  result.points = std::move(points);
  return result;
}

}  // namespace

PrimitiveFieldSampling sample_primitive_fields(const EvalContext& eval, const Document& document,
    PrimitiveIntent& sampled, AffineTransform world) {
  const auto kind = sampled.kind;
  return sample_fields(eval, document, sampled, world, primitive_field_targets(sampled),
      [](const PrimitiveIntent& value, std::string_view property) { return primitive_field_value(value, property); },
      [](PrimitiveIntent& value, std::string_view property, double number) { set_primitive_field_value(value, property, number); },
      [kind](std::string_view property) { return primitive_field_default_per_point(kind, property); });
}

PrimitiveFieldSampling sample_graph_primitive_fields(const GraphPrimitiveFields& fields, PrimitiveIntent& sampled,
    AffineTransform node_matrix) {
  sampled.field_assignments = fields.layers;
  return sample_primitive_fields(fields.eval, *fields.document, sampled, compose(fields.owner_world, node_matrix));
}

std::optional<PrimitivePointFields> hypocycloid_level_points(const PrimitiveFieldSampling& sampling, std::uint32_t level) {
  if (!sampling.points) return std::nullopt;
  auto points = *sampling.points;
  points.hypocycloid_level = level;
  return points;
}

}  // namespace vecto::core
