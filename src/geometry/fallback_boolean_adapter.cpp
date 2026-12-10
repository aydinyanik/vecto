#include "vecto/core/evaluator.hpp"
#include "vecto/geometry/grid_split.hpp"

#include <numeric>

namespace vecto::core {

BooleanPathOperationResult evaluate_boolean_paths(
    const std::vector<std::shared_ptr<const CanonicalPath>>& operands,
    BooleanMode mode, const BooleanEvaluationOptions& options) {
  // Path-only callers carry no cutter travel; Punch removes like Difference.
  if (mode == BooleanMode::punch) mode = BooleanMode::difference;
  BooleanPathOperationResult result;
  std::vector<std::shared_ptr<const CanonicalPath>> eligible;
  for (const auto& operand : operands) {
    if (!operand || operand->elements.empty()) continue;
    eligible.push_back(operand);
    for (const auto& element : operand->elements) {
      if (element.verb == PathVerb::move) ++result.input_contours;
      else if (element.verb != PathVerb::close) ++result.input_segments;
    }
  }
  if (mode == BooleanMode::compound) {
    auto output = std::make_shared<CanonicalPath>();
    output->fill_rule = options.compound_fill_rule;
    output->elements.reserve(std::accumulate(
        eligible.begin(), eligible.end(), std::size_t{},
        [](std::size_t total, const auto& operand) {
          return total + operand->elements.size();
        }));
    bool first = true;
    for (const auto& operand : eligible) {
      output->elements.insert(output->elements.end(), operand->elements.begin(),
                              operand->elements.end());
      output->bounds = first ? operand->bounds : united(output->bounds, operand->bounds);
      first = false;
    }
    result.result_contours = result.input_contours;
    result.result_segments = result.input_segments;
    result.path = std::move(output);
    return result;
  }
  result.warning = "robust Boolean PathOps backend is unavailable in this dependency-gated build";
  return result;
}

CanonicalPath expand_canonical_stroke(const CanonicalPath&, double,
                                      StrokeCap, StrokeJoin, double,
                                      const std::vector<double>&, double) {
  // Dependency-gated builds cannot authoritatively expand strokes without the
  // Skia stroke backend. Return no geometry rather than baking an approximation.
  return {};
}

BooleanPathOperationResult normalize_canonical_fill(const CanonicalPath&) {
  BooleanPathOperationResult result;
  result.warning = "Glyph contour overlap resolution requires the PathOps backend";
  return result;
}

bool robust_boolean_backend_available() noexcept { return false; }

}  // namespace vecto::core

namespace vecto::geometry {
GridCellClipper prepare_grid_cell_clipper(const core::CanonicalPath&,
    core::GridSplitOutput, core::GridSplitFit) {
  return [](const GridCell&) { return core::CanonicalPath{}; };
}
}  // namespace vecto::geometry
