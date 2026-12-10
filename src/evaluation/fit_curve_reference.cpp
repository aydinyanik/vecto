#include "fit_curve_reference.hpp"
#include "vecto/core/document_algorithms.hpp"

namespace vecto::core {
std::shared_ptr<const CanonicalPath> resolve_fit_curve_boundary(
    const Document&,const Uuid& source,AffineTransform world_to_modifier,
    const GeometryReferenceResolver& resolve) {
  auto result=std::make_shared<CanonicalPath>();bool first=true;
  for(const auto& item:resolve(source)) {
    if(!item.path||item.path->elements.empty())continue;
    const auto path=transform_canonical_path(item.path,compose(world_to_modifier,item.world_matrix));
    if(first) {result->bounds=path->bounds;result->fill_rule=path->fill_rule;first=false;}
    else result->bounds=united(result->bounds,path->bounds);
    result->elements.insert(result->elements.end(),path->elements.begin(),path->elements.end());
  }
  return first?nullptr:result;
}
} // namespace vecto::core
