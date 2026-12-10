#include "generate_path_dispatch.hpp"
#include "grid_split_evaluator.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/growth_intent.hpp"
#include "vecto/geometry/growth.hpp"
#include "vecto/geometry/maze.hpp"
#include <memory>

namespace vecto::core {

GeneratePathDispatch evaluate_generate_paths(const GeneratePathInputs& inputs,
    const GenerateModifierIntent& intent, std::size_t segment_budget,
    const geometry::GenerateEvaluationContext& context) {
  static const std::vector<CanonicalPath> none;
  const auto& paths = inputs.paths ? *inputs.paths : none;
  GeneratePathDispatch result;
  if (intent.kind == GenerateModifierKind::maze) {
    result.generated = geometry::evaluate_maze(paths, intent.maze, segment_budget,
        inputs.maze_rectangle_fallback, inputs.maze_cutters, true);
  } else if (intent.kind == GenerateModifierKind::sdf_blend) {
    std::vector<geometry::SdfBlendInput> sdf_inputs;
    sdf_inputs.reserve(paths.size());
    for (std::size_t index = 0; index < paths.size(); ++index)
      sdf_inputs.push_back({paths[index], index < inputs.logical_sources.size() ? inputs.logical_sources[index] : index});
    result.generated = geometry::evaluate_sdf_blend(sdf_inputs, intent, segment_budget, context);
  } else if (is_growth_kind(intent.kind)) {
    auto growth = geometry::evaluate_growth(paths, inputs.points, intent, segment_budget, context);
    result.generated = std::move(growth.geometry);
    result.warning = std::move(growth.warning);
  } else if (intent.kind == GenerateModifierKind::connect_nearest) {
    result.generated = geometry::evaluate_connect_nearest(paths, inputs.points, intent, segment_budget, inputs.connect_effect);
  } else if (intent.kind == GenerateModifierKind::grid_split) {
    result.generated = evaluate_grid_split(paths, intent, context, segment_budget);
  } else {
    std::vector<CanonicalPath> operation_input = paths;
    if ((intent.kind == GenerateModifierKind::path_outline || intent.kind == GenerateModifierKind::extrude) && paths.size() > 1) {
      std::vector<std::shared_ptr<const CanonicalPath>> operands;
      operands.reserve(paths.size());
      for (const auto& path : paths) operands.push_back(std::make_shared<const CanonicalPath>(path));
      const auto combined = evaluate_boolean_paths(operands, BooleanMode::union_,
          {context.quality, context.quality == EvaluationQuality::interactive ? 0.75 : 0.25});
      if (!combined.warning && combined.path) {
        operation_input = {*combined.path};
      } else if (intent.kind == GenerateModifierKind::path_outline) {
        result.aggregate_failed = true;
        return result;
      }
    }
    result.generated = geometry::evaluate_generate(operation_input, intent, segment_budget, context);
  }
  return result;
}

}  // namespace vecto::core
