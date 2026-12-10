#include "box2d_fluid.hpp"
#include "flip_fluid_internal.hpp"
#include <box2d/box2d.h>
#include <algorithm>
#include <numbers>
#include <stdexcept>

namespace vecto::core {
physics::flip::Boundaries Box2dFluid::capture_boundaries(double dt) const {
  using namespace physics::flip;
  Boundaries out;const auto origin=domain().metric_origin;
  const auto point=[](b2Vec2 p){return Point{p.x,p.y};};
  const auto gravity=point(b2World_GetGravity(world_));std::size_t vertices{};
  for(std::size_t i=0;i<bodies_.size();++i) {
    const auto handle=bodies_[i];BoundaryBody body;
    body.center=sub(point(b2Body_GetWorldCenterOfMass(handle)),origin);
    body.velocity={point(b2Body_GetLinearVelocity(handle)),b2Body_GetAngularVelocity(handle)};
    const bool enabled=b2Body_IsEnabled(handle);
    if(enabled&&b2Body_GetType(handle)==b2_dynamicBody) {
      const double mass=b2Body_GetMass(handle),inertia=b2Body_GetRotationalInertia(handle);
      body.inverse_mass=mass>0?1/mass:0;body.inverse_inertia=inertia>0?1/inertia:0;
      body.velocity.linear=mul(add(body.velocity.linear,mul(gravity,b2Body_GetGravityScale(handle)*dt)),1/(1+dt*b2Body_GetLinearDamping(handle)));
      body.velocity.angular/=1+dt*b2Body_GetAngularDamping(handle);
    }
    out.bodies.push_back(body);
    if(!enabled)continue; // A broken source or lost fragment leaves no boundary.
    if(i<definition_.bodies.size()&&definition_.bodies[i].soft_body)continue; // Material triangles, not node disks or first-endpoint fixtures.
    std::vector<b2ShapeId> shapes(std::size_t(b2Body_GetShapeCount(handle)));
    b2Body_GetShapes(handle,shapes.data(),int(shapes.size()));
    for(const auto shape:shapes) {
      if(b2Shape_IsSensor(shape))continue;
      BoundaryPolygon polygon;
      const auto append=[&](b2Vec2 p){polygon.vertices.push_back({sub(point(b2Body_GetWorldPoint(handle,p)),origin),i});};
      if(b2Shape_GetType(shape)==b2_polygonShape) {
        const auto p=b2Shape_GetPolygon(shape);
        for(int k=0;k<p.count;++k)append(p.vertices[k]);
      }else if(b2Shape_GetType(shape)==b2_circleShape) {
        const auto p=b2Shape_GetCircle(shape);const double radius=p.radius/std::cos(std::numbers::pi/32);
        for(int k=0;k<32;++k){const double a=2*std::numbers::pi*k/32;append({float(p.center.x+radius*std::cos(a)),float(p.center.y+radius*std::sin(a))});}
      }else if(b2Shape_GetType(shape)==b2_capsuleShape) {
        const auto p=b2Shape_GetCapsule(shape);const double angle=std::atan2(p.center2.y-p.center1.y,p.center2.x-p.center1.x);
        const double radius=p.radius/std::cos(std::numbers::pi/32);
        for(int end=0;end<2;++end)for(int k=0;k<=16;++k) {
          const auto c=end?p.center2:p.center1;const double a=angle+std::numbers::pi*(.5+end+double(k)/16);
          append({float(c.x+radius*std::cos(a)),float(c.y+radius*std::sin(a))});
        }
      }else throw std::runtime_error("FLIP: collider has no closed collision region");
      vertices+=polygon.vertices.size();out.polygons.push_back(std::move(polygon));
    }
  }
  for(const auto& soft:definition_.soft_bodies) {
    std::vector<std::size_t> indices;
    for(const auto& id:soft.bodies) {
      const auto found=std::ranges::find(definition_.bodies,id,[](const auto& b){return b.intent.owner;});
      if(found==definition_.bodies.end())throw std::runtime_error("FLIP: missing material boundary node");
      indices.push_back(std::size_t(found-definition_.bodies.begin()));
    }
    for(const auto& triangle:soft.mesh.triangles) {
      BoundaryPolygon polygon;
      for(int k=2;k>=0;--k){const auto index=indices[triangle[k]];polygon.vertices.push_back({out.bodies[index].center,index});}
      if(cross(sub(polygon.vertices[1].position,polygon.vertices[0].position),sub(polygon.vertices[2].position,polygon.vertices[0].position))<=0)
        throw std::runtime_error("FLIP: inverted material boundary triangle");
      vertices+=3;out.polygons.push_back(std::move(polygon));
    }
  }
  if(out.bodies.size()>max_boundary_bodies||vertices>max_boundary_vertices)
    throw std::runtime_error("FLIP: shared collider boundary budget exhausted");
  return out;
}
} // namespace vecto::core
