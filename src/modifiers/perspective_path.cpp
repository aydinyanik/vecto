#include "vecto/core/perspective.hpp"
#include "vecto/core/evaluator.hpp"

namespace vecto::core {
std::shared_ptr<const CanonicalPath> project_perspective_path(
    const std::shared_ptr<const CanonicalPath>& source, const ProjectiveTransform& mapping) {
  if (!source || !mapping.inverted()) return {};
  static const BendIntent prototype;
  auto intent = prototype;
  intent.kind = DeformerKind::perspective;
  intent.perspective_horizontal = 1;
  BendEvaluationContext context;
  context.projective = mapping;
  const auto result = evaluate_bend_path(source, intent, {0, 0, 320, 240}, context);
  return result.warning ? nullptr : result.path;
}
} // namespace vecto::core
