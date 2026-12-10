#include "box2d_fluid.hpp"
#include "box2d_fluid_contacts.hpp"
#include "flip_fluid_internal.hpp"
#include <algorithm>
#include <numbers>
#include <unordered_set>
#include <stdexcept>

namespace vecto::core {
void Box2dFluid::capture_constraints(physics::flip::Boundaries& out,double dt) const {
  using namespace physics::flip;
  const auto point=[](b2Vec2 p){return Point{p.x,p.y};};
  std::vector<b2BodyId> handles(bodies_.begin(),bodies_.end());
  const auto index=[&](b2BodyId id) {
    const auto it=std::ranges::find_if(handles,[&](auto other){return B2_ID_EQUALS(id,other);});
    if(it!=handles.end())return std::size_t(it-handles.begin());
    if(b2Body_GetType(id)!=b2_staticBody)throw std::runtime_error("FLIP: constraint references an uncompiled dynamic body");
    handles.push_back(id);BoundaryBody body;body.center=sub(point(b2Body_GetWorldCenterOfMass(id)),domain().metric_origin);
    out.bodies.push_back(body);return out.bodies.size()-1;
  };
  const auto finish=[&](BoundaryRow row,double error,double hertz,double damping) {
    double inverse{};
    for(const auto& t:row.terms){const auto& b=out.bodies[t.body];inverse+=dot(t.jacobian.linear,t.jacobian.linear)*b.inverse_mass+t.jacobian.angular*t.jacobian.angular*b.inverse_inertia;}
    if(inverse<1e-20)return;
    if(hertz>0) {
      const double omega=2*std::numbers::pi*hertz;
      row.compliance=inverse/(dt*(2*damping*omega+dt*omega*omega));
      row.target=-error*dt*omega*omega*row.compliance/inverse;
    }else row.target=-.2*error/dt;
    out.rows.push_back(std::move(row));
  };
  const auto linear=[&](std::size_t a,std::size_t b,Point pa,Point pb,Point axis,double error,double hertz,double damping,bool unilateral=false) {
    BoundaryRow row;row.unilateral=unilateral;
    row.terms={{a,{mul(axis,-1),-cross(sub(pa,out.bodies[a].center),axis)}},
               {b,{axis,cross(sub(pb,out.bodies[b].center),axis)}}};
    finish(std::move(row),error,hertz,damping);
  };
  const auto angular=[&](std::size_t a,std::size_t b,double error,double hertz,double damping,double sign=1,bool unilateral=false) {
    BoundaryRow row;row.terms={{a,{{},-sign}},{b,{{},sign}}};row.unilateral=unilateral;
    finish(std::move(row),error,hertz,damping);
  };
  const auto motor=[&](BoundaryRow row,double speed,double maximum) {
    if(maximum<=0)return;
    row.target=speed;row.lower=-maximum*dt;row.upper=maximum*dt;out.rows.push_back(std::move(row));
  };
  const auto linear_motor=[&](std::size_t a,std::size_t b,Point pa,Point pb,Point axis,double speed,double maximum) {
    motor({{{a,{mul(axis,-1),-cross(sub(pa,out.bodies[a].center),axis)}},
            {b,{axis,cross(sub(pb,out.bodies[b].center),axis)}}}},speed,maximum);
  };
  std::unordered_set<std::uint64_t> visited;
  for(const auto body:bodies_) {
    std::vector<b2JointId> joints(std::size_t(b2Body_GetJointCount(body)));b2Body_GetJoints(body,joints.data(),int(joints.size()));
    for(const auto joint:joints) {
      if(!visited.insert(b2StoreJointId(joint)).second)continue;
      const auto ha=b2Joint_GetBodyA(joint),hb=b2Joint_GetBodyB(joint);
      if(!b2Body_IsEnabled(ha)||!b2Body_IsEnabled(hb))continue; // released with a broken body
      const auto a=index(ha),b=index(hb);
      const auto pa=sub(point(b2Body_GetWorldPoint(ha,b2Joint_GetLocalAnchorA(joint))),domain().metric_origin);
      const auto pb=sub(point(b2Body_GetWorldPoint(hb,b2Joint_GetLocalAnchorB(joint))),domain().metric_origin);
      const auto delta=sub(pb,pa);const auto kind=b2Joint_GetType(joint);
      float hertz{},damping{};b2Joint_GetConstraintTuning(joint,&hertz,&damping);
      if(kind==b2_revoluteJoint||kind==b2_weldJoint||kind==b2_mouseJoint) {
        double hz=hertz,damp=damping;Point error=delta;
        if(kind==b2_weldJoint){hz=b2WeldJoint_GetLinearHertz(joint);damp=b2WeldJoint_GetLinearDampingRatio(joint);}
        if(kind==b2_mouseJoint){hz=b2MouseJoint_GetSpringHertz(joint);damp=b2MouseJoint_GetSpringDampingRatio(joint);
          error=sub(pb,sub(point(b2MouseJoint_GetTarget(joint)),domain().metric_origin));}
        linear(a,b,pa,pb,{1,0},error.x,hz,damp);linear(a,b,pa,pb,{0,1},error.y,hz,damp);
        if(kind==b2_weldJoint)angular(a,b,b2Joint_GetAngularSeparation(joint),b2WeldJoint_GetAngularHertz(joint),b2WeldJoint_GetAngularDampingRatio(joint));
        if(kind==b2_revoluteJoint&&b2RevoluteJoint_IsSpringEnabled(joint))
          angular(a,b,b2RevoluteJoint_GetAngle(joint)-b2RevoluteJoint_GetTargetAngle(joint),b2RevoluteJoint_GetSpringHertz(joint),b2RevoluteJoint_GetSpringDampingRatio(joint));
        if(kind==b2_revoluteJoint) {
          if(b2RevoluteJoint_IsMotorEnabled(joint))motor({{{a,{{},-1}},{b,{{},1}}}},b2RevoluteJoint_GetMotorSpeed(joint),b2RevoluteJoint_GetMaxMotorTorque(joint));
          if(b2RevoluteJoint_IsLimitEnabled(joint)) {
            const double angle=b2RevoluteJoint_GetAngle(joint),lo=b2RevoluteJoint_GetLowerLimit(joint),hi=b2RevoluteJoint_GetUpperLimit(joint);
            if(angle<lo+.005)angular(a,b,angle-lo,hertz,damping,1,true);
            if(angle>hi-.005)angular(a,b,hi-angle,hertz,damping,-1,true);
          }
        }
      }else if(kind==b2_distanceJoint) {
        const double distance=length(delta);if(distance<1e-10)continue;const auto axis=mul(delta,1/distance);
        if(!b2DistanceJoint_IsSpringEnabled(joint))linear(a,b,pa,pb,axis,distance-b2DistanceJoint_GetLength(joint),hertz,damping);
        else if(b2DistanceJoint_GetSpringHertz(joint)>0)linear(a,b,pa,pb,axis,distance-b2DistanceJoint_GetLength(joint),b2DistanceJoint_GetSpringHertz(joint),b2DistanceJoint_GetSpringDampingRatio(joint));
        if(b2DistanceJoint_IsLimitEnabled(joint)) {
          const double lower=b2DistanceJoint_GetMinLength(joint),upper=b2DistanceJoint_GetMaxLength(joint);
          if(distance<lower+.005)linear(a,b,pa,pb,axis,distance-lower,hertz,damping,true);
          if(distance>upper-.005)linear(a,b,pa,pb,mul(axis,-1),upper-distance,hertz,damping,true);
        }
        if(b2DistanceJoint_IsMotorEnabled(joint))linear_motor(a,b,pa,pb,axis,b2DistanceJoint_GetMotorSpeed(joint),b2DistanceJoint_GetMaxMotorForce(joint));
      }else if(kind==b2_prismaticJoint||kind==b2_wheelJoint) {
        const auto axis=point(b2Body_GetWorldVector(ha,b2Joint_GetLocalAxisA(joint)));const Point normal{-axis.y,axis.x};
        linear(a,b,pa,pb,normal,dot(delta,normal),hertz,damping);
        if(kind==b2_prismaticJoint)angular(a,b,b2Joint_GetAngularSeparation(joint),hertz,damping);
        else if(b2WheelJoint_IsSpringEnabled(joint))linear(a,b,pa,pb,axis,dot(delta,axis),b2WheelJoint_GetSpringHertz(joint),b2WheelJoint_GetSpringDampingRatio(joint));
        const bool prism=kind==b2_prismaticJoint;
        const double translation=dot(delta,axis);
        if(prism?b2PrismaticJoint_IsLimitEnabled(joint):b2WheelJoint_IsLimitEnabled(joint)) {
          const double lo=prism?b2PrismaticJoint_GetLowerLimit(joint):b2WheelJoint_GetLowerLimit(joint);
          const double hi=prism?b2PrismaticJoint_GetUpperLimit(joint):b2WheelJoint_GetUpperLimit(joint);
          if(translation<lo+.005)linear(a,b,pa,pb,axis,translation-lo,hertz,damping,true);
          if(translation>hi-.005)linear(a,b,pa,pb,mul(axis,-1),hi-translation,hertz,damping,true);
        }
        if(prism&&b2PrismaticJoint_IsMotorEnabled(joint))linear_motor(a,b,pa,pb,axis,b2PrismaticJoint_GetMotorSpeed(joint),b2PrismaticJoint_GetMaxMotorForce(joint));
        if(!prism&&b2WheelJoint_IsMotorEnabled(joint))motor({{{a,{{},-1}},{b,{{},1}}}},b2WheelJoint_GetMotorSpeed(joint),b2WheelJoint_GetMaxMotorTorque(joint));
      }else throw std::runtime_error("FLIP: unknown compiled constraint type");
    }
  }
  // Soft edges use material-node weights supplied by World. Native contact
  // softness, speculative separation and push-speed limits match this substep.
  const double native_hertz=std::min(double(contact_tuning_.hertz),.125/dt);
  const double static_omega=4*std::numbers::pi*native_hertz;
  const double static_c=dt*(2*contact_tuning_.damping*static_omega+dt*static_omega*static_omega);
  const double push=contact_tuning_.push_speed*(static_c>0?1+1/static_c:1);
  for(const auto& contact:fluid_contacts(world_,bodies_,definition_)) {
      const auto ha=b2Shape_GetBody(contact.shapeIdA),hb=b2Shape_GetBody(contact.shapeIdB);const auto a=index(ha),b=index(hb);
      const auto normal=point(contact.manifold.normal);
      for(int k=0;k<contact.manifold.pointCount;++k) {
        const auto& p=contact.manifold.points[k];
        const auto pa=sub(point(b2Add(b2Body_GetPosition(ha),p.anchorA)),domain().metric_origin);
        const auto pb=sub(point(b2Add(b2Body_GetPosition(hb),p.anchorB)),domain().metric_origin);
        const auto normal_index=out.rows.size();
        const bool immovable=b2Body_GetType(ha)==b2_staticBody||b2Body_GetType(hb)==b2_staticBody;
        const double hertz=(immovable?2:1)*native_hertz;
        linear(a,b,pa,pb,normal,std::min(0.,double(p.separation)),hertz,contact_tuning_.damping);
        if(out.rows.size()==normal_index)continue;
        auto& row=out.rows.back();row.unilateral=true;
        if(p.separation>0){row.compliance=0;row.target=-p.separation/dt;}
        else row.target=hertz>0?std::min(row.target,push):0;
        const double friction=std::sqrt(double(b2Shape_GetFriction(contact.shapeIdA))*b2Shape_GetFriction(contact.shapeIdB));
        if(friction>0) {
          linear(a,b,pa,pb,{-normal.y,normal.x},0,0,0);
          out.rows.back().friction_normal=normal_index;out.rows.back().friction=friction;
        }
      }
  }
  if(out.rows.size()>8192||out.bodies.size()>max_boundary_bodies)throw std::runtime_error("FLIP: shared constraint response budget exhausted");
}
} // namespace vecto::core
