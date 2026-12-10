#include "soft_body_compiler.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <stdexcept>

namespace vecto::core {
void append_soft_cloner_occurrence(const Document& authored,const RigidBodyIntent& tag,
    const std::vector<const DrawItem*>& items,const Uuid& owner,
    const AffineTransform& initial,const AffineTransform& board_inverse,
    PhysicsDefinition& def,std::stop_token stop) {
  PhysicsDefinition::SoftBody soft;soft.owner=owner;soft.cloner=tag.owner;
  std::vector<CanonicalPath> skins;
  std::vector<std::shared_ptr<const CanonicalPath>> regions;
  for(const auto* item:items) {
    if(stop.stop_requested())throw std::runtime_error("Soft Body construction cancelled");
    const auto matrix=compose(board_inverse,item->world_matrix);
    if(!inverse(matrix))throw std::runtime_error("Soft Body occurrence has a singular source transform");
    auto path=item->path?*item->path:CanonicalPath{};auto skin=path;
    const bool open=std::ranges::count(path.elements,PathVerb::move,&PathElement::verb)!=
        std::ranges::count(path.elements,PathVerb::close,&PathElement::verb);
    if(open) {
      double width=item->stroke?item->stroke->width:0;
      StrokeCap cap=item->stroke?item->stroke->cap:StrokeCap::round;
      StrokeJoin join=StrokeJoin::miter;double miter=4;
      for(const auto& entry:item->appearance_program)if(entry.kind==AppearanceEntryKind::stroke&&entry.stroke_width>width) {
        width=entry.stroke_width;cap=entry.stroke_cap;join=entry.stroke_join;miter=entry.miter_limit;
      }
      path=expand_canonical_stroke(path,width>0?width:3,cap,join,miter);
    }
    const auto transform=[&](CanonicalPath& geometry){for(auto& e:geometry.elements) {
      const int count=e.verb==PathVerb::cubic?3:e.verb==PathVerb::quadratic?2:e.verb==PathVerb::close?0:1;
      for(int i=0;i<count;++i)e.points[i]=transform_point(matrix,e.points[i]);
    }};
    transform(path);transform(skin);
    regions.push_back(std::make_shared<const CanonicalPath>(std::move(path)));
    soft.parts.push_back({0,0,matrix,skin.fill_rule==FillRule::even_odd});skins.push_back(std::move(skin));
  }
  const auto combined=evaluate_boolean_paths(regions,BooleanMode::union_,{});
  if(!combined.path||combined.path->elements.empty())throw std::runtime_error("Cloner occurrence has no Soft Body geometry");
  soft.mesh=geometry::build_soft_body_mesh(*combined.path,tag.collision_tolerance,tag.soft_resolution,stop);
  std::size_t points{};
  for(std::size_t i=0;i<skins.size();++i) {
    auto& part=soft.parts[i];part.first_contour=soft.mesh.skin.size();
    geometry::bind_soft_body_path(soft.mesh,skins[i],tag.collision_tolerance,stop);
    part.contour_end=soft.mesh.skin.size();
    for(auto n=part.first_contour;n<part.contour_end;++n)points+=soft.mesh.skin[n].points.size();
    if(points>8192)throw std::runtime_error("Soft Body occurrence exceeds 8192 bound path points");
  }
  append_soft_body_instance(authored,tag,std::move(soft),initial,def,stop);
}
}
