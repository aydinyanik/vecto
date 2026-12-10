#pragma once
#include "vecto/core/evaluator.hpp"
#include "vecto/core/physics_evaluation.hpp"
#include <algorithm>

namespace vecto::core {
inline const CloneOccurrence* physical_clone_occurrence(const Document& doc,const DrawItem& item) {
  for(const auto& occurrence:item.clone_occurrences) {
    const auto* tag=doc.physics.rigid_body(occurrence.cloner);
    if((tag&&tag->enabled)||doc.physics.physics_bake(occurrence.cloner))return &occurrence;
  }
  return nullptr;
}
inline Uuid physical_clone_id(const CloneOccurrence& occurrence) {
  return Uuid{occurrence.cloner.text()+"/clone/"+occurrence.path};
}
inline void compile_clone_motion(const Document& authored,const DrawItem& item,
    const CloneOccurrence& occurrence,CollisionBody& body) {
  std::vector<Uuid> chain;
  for(auto id=std::optional{occurrence.source};id&&!authored.find_artboard(*id);id=authored.parent_of(*id))chain.push_back(*id);
  std::ranges::reverse(chain);
  for(const auto& id:chain) {
    PhysicsTransformInput input{*authored.transform_of(id),{}};
    for(const auto property:{kTransformPositionX,kTransformPositionY,kTransformRotation})
      if(const auto* track=authored.find_raw_only_animation_track(id,property);track&&track->enabled&&!track->keys.empty())input.tracks.push_back(*track);
    body.motion.push_back(std::move(input));
    for(const auto& generated:item.clone_occurrences)if(generated.cloner==id) {
      const auto& m=generated.placement;TransformIntent transform;
      transform.affine=std::array{m.a,m.b,m.c,m.d,m.tx,m.ty};
      body.motion.push_back({transform,{}});
    }
  }
}
inline std::size_t clone_body_bytes(const CollisionBody& body) {
  std::size_t bytes=sizeof(body)+body.occurrence_path.capacity()+body.intent.owner.text().capacity()+body.intent.id.text().capacity();
  if(body.cloner)bytes+=body.cloner->text().capacity();
  for(const auto& piece:body.pieces)bytes+=sizeof(piece)+piece.size()*sizeof(Point);
  for(const auto& input:body.motion) {
    bytes+=sizeof(input);
    for(const auto& track:input.tracks)bytes+=sizeof(track)+track.keys.size()*sizeof(AnimationKey);
  }
  return bytes;
}
} // namespace vecto::core
