#pragma once
#include "box2d_fluid.hpp"
#include <algorithm>
#include <set>
#include <stdexcept>

namespace vecto::core {
inline b2Manifold fluid_contact_manifold(b2ShapeId& a,b2ShapeId& b) {
  if(b2Shape_GetType(a)<b2Shape_GetType(b))std::swap(a,b);
  const auto ta=b2Shape_GetType(a),tb=b2Shape_GetType(b);
  const auto xa=b2Body_GetTransform(b2Shape_GetBody(a)),xb=b2Body_GetTransform(b2Shape_GetBody(b));
  if(ta==b2_polygonShape) {
    const auto pa=b2Shape_GetPolygon(a);
    if(tb==b2_polygonShape){const auto pb=b2Shape_GetPolygon(b);return b2CollidePolygons(&pa,xa,&pb,xb);}
    if(tb==b2_capsuleShape){const auto pb=b2Shape_GetCapsule(b);return b2CollidePolygonAndCapsule(&pa,xa,&pb,xb);}
    if(tb==b2_circleShape){const auto pb=b2Shape_GetCircle(b);return b2CollidePolygonAndCircle(&pa,xa,&pb,xb);}
  }else if(ta==b2_capsuleShape) {
    const auto pa=b2Shape_GetCapsule(a);
    if(tb==b2_capsuleShape){const auto pb=b2Shape_GetCapsule(b);return b2CollideCapsules(&pa,xa,&pb,xb);}
    if(tb==b2_circleShape){const auto pb=b2Shape_GetCircle(b);return b2CollideCapsuleAndCircle(&pa,xa,&pb,xb);}
  }else if(ta==b2_circleShape&&tb==b2_circleShape) {
    const auto pa=b2Shape_GetCircle(a),pb=b2Shape_GetCircle(b);return b2CollideCircles(&pa,xa,&pb,xb);
  }
  throw std::runtime_error("FLIP: unsupported native contact geometry");
}
inline std::vector<b2ContactData> fluid_contacts(b2WorldId world,std::span<const b2BodyId> bodies,
                                                const PhysicsDefinition& definition) {
  std::vector<b2ContactData> result;
  std::set<std::pair<std::uint64_t,std::uint64_t>> visited;
  // Published contact data belongs to the previous native step. Query the same
  // native broad phase and recompute current manifolds, including new contacts,
  // before predicting pressure. Never feed a one-substep-old gap to the solver.
  for(std::size_t i=0;i<bodies.size();++i) {
    const auto body=bodies[i];
    // Indices past the compiled bodies are Breakable fragments. Hundreds of debris
    // contacts would swamp the coupled response, so fragments take pressure as free
    // bodies and the native step alone resolves their contacts.
    if(i>=definition.bodies.size()||definition.bodies[i].soft_body||!b2Body_IsEnabled(body)||
        b2Body_GetType(body)!=b2_dynamicBody)continue;
    std::vector<b2ShapeId> shapes(std::size_t(b2Body_GetShapeCount(body)));
    b2Body_GetShapes(body,shapes.data(),int(shapes.size()));
    std::vector<b2JointId> joints(std::size_t(b2Body_GetJointCount(body)));
    b2Body_GetJoints(body,joints.data(),int(joints.size()));
    for(const auto shape:shapes) {
      if(b2Shape_IsSensor(shape))continue;
      auto box=b2Shape_GetAABB(shape);
      constexpr float speculative_distance=.02f;
      box.lowerBound=b2Sub(box.lowerBound,{speculative_distance,speculative_distance});
      box.upperBound=b2Add(box.upperBound,{speculative_distance,speculative_distance});
      std::vector<b2ShapeId> candidates;
      b2World_OverlapAABB(world,box,b2DefaultQueryFilter(),[](b2ShapeId id,void* context){
        auto& ids=*static_cast<std::vector<b2ShapeId>*>(context);
        if(ids.size()>=8192)return false;
        ids.push_back(id);return true;
      },&candidates);
      if(candidates.size()>=8192)throw std::runtime_error("FLIP: native contact query budget exceeded");
      std::ranges::sort(candidates,{},[](auto id){return b2StoreShapeId(id);});
      for(const auto other:candidates) {
        const auto other_body=b2Shape_GetBody(other);
        if(B2_ID_EQUALS(body,other_body)||b2Shape_IsSensor(other))continue;
        const auto found=std::ranges::find_if(bodies,[&](auto id){return B2_ID_EQUALS(id,other_body);});
        const auto at=std::size_t(found-bodies.begin());
        if(at>=definition.bodies.size()?at<bodies.size():bool(definition.bodies[at].soft_body))continue;
        const auto fa=b2Shape_GetFilter(shape),fb=b2Shape_GetFilter(other);
        const bool collides=fa.groupIndex!=0&&fa.groupIndex==fb.groupIndex?fa.groupIndex>0:
            (fa.maskBits&fb.categoryBits)!=0&&(fb.maskBits&fa.categoryBits)!=0;
        if(!collides||std::ranges::any_of(joints,[&](auto joint){return !b2Joint_GetCollideConnected(joint)&&
            (B2_ID_EQUALS(b2Joint_GetBodyA(joint),other_body)||B2_ID_EQUALS(b2Joint_GetBodyB(joint),other_body));}))continue;
        const auto sa=b2StoreShapeId(shape),sb=b2StoreShapeId(other);
        if(!visited.emplace(std::min(sa,sb),std::max(sa,sb)).second)continue;
        b2ContactData contact{};contact.shapeIdA=shape;contact.shapeIdB=other;
        contact.manifold=fluid_contact_manifold(contact.shapeIdA,contact.shapeIdB);
        if(contact.manifold.pointCount)result.push_back(contact);
        if(result.size()>4096)throw std::runtime_error("FLIP: native contact response budget exceeded");
      }
    }
  }
  return result;
}
} // namespace vecto::core
