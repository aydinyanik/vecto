#include "soft_body_compiler.hpp"
#include "vecto/core/document.hpp"
#include <cmath>
#include <iterator>
#include <numbers>
#include <stdexcept>

namespace vecto::core {
void append_soft_body_instance(const Document& authored,const RigidBodyIntent& tag,
    PhysicsDefinition::SoftBody soft,const AffineTransform& initial,
    PhysicsDefinition& def,std::stop_token stop) {
  soft.initial=initial;
  const double units=def.world.units_per_meter,radius=soft.mesh.collision_radius;
  if(radius/units<1e-6||radius/units>10||def.bodies.size()+soft.mesh.vertices.size()>2048)
    throw std::runtime_error("Soft Body exceeds metric size or combined 2048-body limit; adjust physics units");
  std::vector<double> masses(soft.mesh.vertices.size());
  for(const auto& tri:soft.mesh.triangles) {
    const auto a=soft.mesh.vertices[tri[0]],b=soft.mesh.vertices[tri[1]],c=soft.mesh.vertices[tri[2]];
    const double share=tag.density*((b.x-a.x)*(c.y-a.y)-(b.y-a.y)*(c.x-a.x))/(6*units*units);
    for(auto i:tri)masses[i]+=share;
  }
  for(std::size_t i=0;i<3;++i) {
    const auto& field=kPhysicsNumbers[10+i];soft.material[i]=tag.*field.member;
    if(const auto* t=authored.find_raw_only_animation_track(tag.owner,field.id);t&&t->enabled&&!t->keys.empty())soft.tracks[i]=*t;
  }
  std::vector<CollisionBody> bodies;
  for(std::size_t i=0;i<soft.mesh.vertices.size();++i) {
    if(stop.stop_requested())throw std::runtime_error("Soft Body construction cancelled");
    const auto p=soft.mesh.vertices[i];
    if(std::hypot(p.x-def.world.origin.x,p.y-def.world.origin.y)/units>10000||masses[i]<1e-8)
      throw std::runtime_error("Soft Body node is outside supported metric extents or mass");
    CollisionBody body;body.intent=tag;body.soft_body=soft.owner;body.cloner=soft.cloner;body.particle_mass=masses[i];
    body.intent.owner=Uuid{soft.owner.text()+"/soft/"+std::to_string(i)};body.intent.id=body.intent.owner;
    body.intent.fixed_rotation=true;body.intent.angular_velocity=0;body.intent.settings_link.reset();
    const double omega=tag.angular_velocity*std::numbers::pi/180;
    body.intent.velocity_x-=omega*(p.y-initial.ty)/units;body.intent.velocity_y+=omega*(p.x-initial.tx)/units;
    if(std::hypot(body.intent.velocity_x,body.intent.velocity_y)>100)
      throw std::runtime_error("Soft Body initial velocity exceeds 100 m/s");
    body.initial.tx=p.x;body.initial.ty=p.y;body.radius=soft.mesh.collision_radii[i];
    if(const auto* t=authored.find_raw_only_animation_track(tag.owner,"physics.gravity_scale");t&&t->enabled&&!t->keys.empty())body.gravity_track=*t;
    soft.bodies.push_back(body.intent.owner);bodies.push_back(std::move(body));
  }
  def.bodies.insert(def.bodies.end(),std::make_move_iterator(bodies.begin()),std::make_move_iterator(bodies.end()));
  def.soft_bodies.push_back(std::move(soft));
}
}
