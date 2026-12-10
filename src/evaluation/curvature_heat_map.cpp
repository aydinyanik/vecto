#include "curvature_heat_map.hpp"
#include "curvature_field_sampler.hpp"
#include "field_heat_map.hpp"
#include "vecto/core/evaluated_curvature.hpp"

namespace vecto::core {
std::shared_ptr<const FieldHeatMap> curvature_heat_map(const FieldHeatMapRequest& request) {
  const auto& source = request.sources.front();
  const auto& prepared = *source.curvature.prepared;
  auto parameter = std::make_shared<EvaluatedCurvatureParameter>();
  parameter->analysis = prepared.analysis(); parameter->geometry_key = prepared.analysis()->key();
  parameter->rays = prepared.analysis()->rays(); parameter->settings = prepared.settings();
  parameter->owner_to_world = prepared.owner_to_world(); parameter->invert = source.field.invert;
  parameter->value = true;
  auto result = std::make_shared<FieldHeatMap>();
  result->world_bounds = request.world_bounds; result->curvature = std::move(parameter);
  return result;
}
}  // namespace vecto::core
