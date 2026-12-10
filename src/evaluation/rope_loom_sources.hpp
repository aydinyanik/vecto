#pragma once
#include "vecto/core/evaluator.hpp"
#include "vecto/core/rope.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <stdexcept>

namespace vecto::core {
// The caller supplies the simulation-start snapshot. This is ordinary geometry
// evaluation, never evaluate_frame(), so rest construction cannot feed back poses.
inline bool loom_rope_source(const Document& doc,const Uuid& id) {
  const auto* g=doc.find_generate_modifier(id);const auto* r=doc.physics.rope(id);
  return g&&g->kind==GenerateModifierKind::point_loom&&r&&r->enabled;
}
inline void prepare_loom_rope_sources(Document& snapshot,const Uuid& artboard) {
  for(const auto& r:snapshot.physics.ropes())if(loom_rope_source(snapshot,r.owner)) {
    const auto* board=snapshot.owning_artboard(r.owner);if(!board||board->id!=artboard)continue;
    auto loom=*snapshot.find_generate_modifier(r.owner);
    loom.geometry_output=GenerateModifierIntent{}.geometry_output;
    (void)snapshot.replace_generate_modifier(r.owner,loom);
    for(auto id=std::optional{r.owner};id&&!snapshot.find_artboard(*id);id=snapshot.parent_of(*id))
      (void)snapshot.set_visibility({*id},Visibility::on);
  }
}
inline std::vector<DrawItem> evaluate_loom_rope_sources(const Document& doc,const Uuid& artboard) {
  if(std::ranges::none_of(doc.physics.ropes(),[&](const auto& r){return loom_rope_source(doc,r.owner);}))return {};
  auto snapshot=doc;prepare_loom_rope_sources(snapshot,artboard);
  RectangleEvaluator geometry;geometry.set_quality(EvaluationQuality::final);
  const auto evaluated=geometry.evaluate(snapshot,artboard);std::vector<DrawItem> items;
  if(evaluated.scene)for(const auto& item:evaluated.scene->items)
    if(item.artboard_owner==artboard&&item.loom_strand&&loom_rope_source(snapshot,item.source)) {
      if(items.size()>=2048)throw std::runtime_error("Point Loom exceeds the shared 2048-rope segment budget");
      items.push_back(item);
    }
  return items;
}
// Ephemeral adapter into the existing mandatory-anchor rope sampler. These IDs
// identify evaluated material only; no generated anchor is inserted into intent.
inline PathIntent loom_rope_path(const DrawItem& item,const AffineTransform& world_to_owner,
                                 const RopeIntent& rope) {
  if(!item.path||item.path->elements.size()<2||item.path->elements.size()>257)
    throw std::runtime_error("Point Loom strand needs 2–257 source anchors for Rope");
  const auto matrix=compose(world_to_owner,item.world_matrix);
  const auto key=rope.owner.text()+"/loom/"+std::to_string(*item.loom_strand);
  PathIntent path;path.id=rope.owner;path.contours.emplace_back();auto& contour=path.contours.back();
  // Ropes are open: a closed Pivots strand keeps its closing segment, so the rope
  // rests on the closed shape with both ends at the first pivot, but the ends are not joined.
  for(std::size_t i=0;i<item.path->elements.size();++i) {
    const auto& element=item.path->elements[i];
    if(i>1&&i+1==item.path->elements.size()&&element.verb==PathVerb::close)break;
    if((i==0&&element.verb!=PathVerb::move)||(i&&element.verb!=PathVerb::line&&element.verb!=PathVerb::cubic))
      throw std::runtime_error("Point Loom Rope needs open line or cubic strands");
    PathAnchorIntent anchor;anchor.id=Uuid{key+"/anchor/"+std::to_string(i)};
    anchor.position=transform_point(matrix,element.points[element.verb==PathVerb::cubic?2:0]);
    if(element.verb==PathVerb::cubic) {
      const auto a=transform_point(matrix,element.points[0]),b=transform_point(matrix,element.points[1]);
      auto& previous=contour.anchors.back();
      previous.outgoing=Point{a.x-previous.position.x,a.y-previous.position.y};
      anchor.incoming=Point{b.x-anchor.position.x,b.y-anchor.position.y};
    }
    if(i)contour.segments.push_back(Uuid{key+"/segment/"+std::to_string(i-1)});
    contour.anchors.push_back(anchor);
  }
  for(const auto& output:rope.pin_outputs) {
    PointSelectionTag tag;tag.id=Uuid{output};tag.name=output;
    for(std::size_t i=0;i<contour.anchors.size();++i)
      if(selection_contains(*item.path,{rope.owner,output},i))tag.members.push_back(contour.anchors[i].id);
    path.point_selection_tags.push_back(std::move(tag));
  }
  return path;
}
}
