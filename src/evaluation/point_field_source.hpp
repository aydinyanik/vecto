#pragma once
#include "population_field_sampling.hpp"
#include "point_source_evaluator.hpp"
#include "physics_spatial_sampling.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/spatial.hpp"
#include "vecto/core/primitive_frame.hpp"

namespace vecto::core {
inline std::shared_ptr<const PointFieldIndex> point_field_cloud(const Document& document, const Uuid& source,
                                                               const EvaluatedPointSource& cloud) {
  const auto transform = spatial_world(document,source);
  if (!transform || cloud.warning) return {};
  std::vector<FieldPoint> points; points.reserve(cloud.points.size());
  for (const auto& point : cloud.points) points.push_back({transform->map({point.position.x,point.position.y,0}),0,{}});
  return std::make_shared<PointFieldIndex>(std::move(points));
}
inline std::shared_ptr<const PointFieldIndex> point_field_controls(const Document& document, const Uuid& source, bool handles) {
  const auto transform=spatial_world(document,source);
  if (!transform) return {};
  if (const auto* value=document.find_path(source)) {
    std::vector<FieldPoint> points;
    for (const auto& contour:value->contours) for (const auto& anchor:contour.anchors) {
      const auto append=[&](Point point) { points.push_back({transform->map({point.x,point.y,0}),0,{}}); };
      append(anchor.position);
      if (handles) {
        if (anchor.incoming) append(*anchor.incoming);
        if (anchor.outgoing) append(*anchor.outgoing);
      }
    }
    return std::make_shared<PointFieldIndex>(std::move(points));
  }
  std::optional<CanonicalPath> path;
  if (const auto* value=document.find_primitive(source)) path=make_primitive_path(artboard_sized_primitive(document,*value));
  if (!path) return {};
  std::vector<FieldPoint> points;
  for (const auto& element:path->elements) {
    if (element.verb==PathVerb::close) continue;
    const unsigned last=element.verb==PathVerb::cubic?2u:element.verb==PathVerb::quadratic?1u:0u;
    for (auto index=handles?0u:last;index<=last;++index) {
      const auto point=element.points[index]; points.push_back({transform->map({point.x,point.y,0}),0,{}});
    }
  }
  return std::make_shared<PointFieldIndex>(std::move(points));
}
// A walk or particle tick resolves its own clouds through the context. Without one, the source is
// evaluated privately with no images; `resolving` breaks dependency cycles.
inline std::shared_ptr<const PointFieldIndex> prepare_point_field(const EvalContext& context, const Document& document,
                                                                 const Uuid& source, bool handles) {
  if (const auto controls=point_field_controls(document,source,handles)) return controls;
  if (context.points) return context.points(source,handles);
  if (!document.point_source(source)) return {};
  auto cache=make_point_source_cache();
  std::vector<Uuid> resolving;
  PointSourceResolver resolve;
  auto isolated=context;
  isolated.images={};
  isolated.points=[&](const Uuid& id,bool) -> std::shared_ptr<const PointFieldIndex> {
    const auto cloud=resolve(id);
    return cloud?point_field_cloud(document,id,*cloud):nullptr;
  };
  resolve=[&](const Uuid& id)->std::shared_ptr<const EvaluatedPointSource> {
    if (resolving.size()>=32 || std::ranges::find(resolving,id)!=resolving.end()) return {};
    resolving.push_back(id);
    auto output=evaluate_point_source(isolated,document,id,{},*cache,EvaluationQuality::interactive,resolve);
    resolving.pop_back();return output;
  };
  const auto cloud=resolve(source);
  return cloud?point_field_cloud(document,source,*cloud):nullptr;
}
} // namespace vecto::core
