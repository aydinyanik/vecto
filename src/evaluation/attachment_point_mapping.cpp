#include "attachment_point_mapping.hpp"
#include "vecto/core/evaluator.hpp"

namespace vecto::core {
std::shared_ptr<const std::vector<AttachmentPoint>> attachment_point_map(const Document& doc,
    const BendIntent& bend, Rect scope, const BendEvaluationContext& context, const DrawItem& item, AffineTransform host) {
  auto result = std::make_shared<std::vector<AttachmentPoint>>();
  const auto local = inverse(host);
  if (!local) return result;
  const auto points = attachment_points(doc, item.source.empty() ? item.owner : item.source, &item);
  result->reserve(points.size());
  for (auto point : points) {
    const auto mapped = map_deformer_point(transform_point(*local, point.position), bend, scope, context);
    if (mapped.point) { point.position = *mapped.point; result->push_back(std::move(point)); }
  }
  return result;
}
}
