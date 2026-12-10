#pragma once
#include "rope_loom_sources.hpp"
#include "vecto/core/physics_evaluation.hpp"

namespace vecto::core {
// The physics adapter receives sampled positions through its immutable input;
// it does not depend on, or own the implementation of, document evaluation.
inline PhysicsLoomPinSampler make_loom_pin_sampler(std::shared_ptr<const Document> document,Uuid artboard) {
  auto evaluator=std::make_shared<RectangleEvaluator>();
  evaluator->set_quality(EvaluationQuality::final);evaluator->set_text_cache_budget(0);
  return [document=std::move(document),artboard=std::move(artboard),evaluator=std::move(evaluator)]
      (double frame,std::span<const CollisionBody> bodies,std::stop_token stop)->PhysicsLoomPinSample {
    if(stop.stop_requested())return {};
    const auto evaluated=evaluator->evaluate_frame(*document,frame,artboard);
    if(stop.stop_requested())return {};
    if(!evaluated.scene||evaluated.warning)
      throw std::runtime_error("Animated Loom pin geometry could not be evaluated"+
          (evaluated.warning?": "+evaluated.warning->detail:std::string{}));
    const auto* sampled=evaluator->frame_document();
    const auto* board=sampled?sampled->find_artboard(artboard):nullptr;
    const auto to_board=board?inverse(affine_from(board->transform)):std::nullopt;
    if(!to_board)throw std::runtime_error("Animated Loom pin artboard transform is singular");
    std::unordered_map<std::string,const DrawItem*> strands;
    std::size_t bytes=evaluated.scene->items.capacity()*sizeof(DrawItem);
    for(const auto& item:evaluated.scene->items) {
      if(item.path)bytes+=sizeof(CanonicalPath)+item.path->elements.capacity()*sizeof(item.path->elements[0])+
          item.path->selections.capacity()*sizeof(item.path->selections[0]);
      if(item.artboard_owner==artboard&&item.loom_strand)
        strands.emplace(item.source.text()+"/loom/"+std::to_string(*item.loom_strand),&item);
    }
    // Include retained drawing/branch copies, not just the published path view.
    PhysicsLoomPinSample result;result.retained_geometry_bytes=4*bytes;result.positions.resize(bodies.size());
    for(std::size_t i=0;i<bodies.size();++i)if(const auto& pin=bodies[i].loom_pin) {
      const auto found=strands.find(pin->owner.text()+"/loom/"+std::to_string(pin->strand));
      if(found==strands.end()||!found->second->path||found->second->path->elements.size()!=pin->knot_count||pin->knot>=pin->knot_count)
        throw std::runtime_error("Animated Point Loom changed a pinned strand's topology; keep source knot membership stable during simulation");
      const auto& item=*found->second;const auto& element=item.path->elements[pin->knot];
      if(element.verb!=PathVerb::move&&element.verb!=PathVerb::line&&element.verb!=PathVerb::cubic)
        throw std::runtime_error("Animated Point Loom pin no longer identifies a curve knot");
      result.positions[i]=transform_point(compose(*to_board,item.world_matrix),element.points[element.verb==PathVerb::cubic?2:0]);
      if(!std::isfinite(result.positions[i].x)||!std::isfinite(result.positions[i].y))throw std::runtime_error("Nonfinite animated Loom pin");
    }
    return result;
  };
}
}
