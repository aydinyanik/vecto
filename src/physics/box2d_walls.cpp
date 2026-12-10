#include "box2d_walls.hpp"
#include "vecto/core/animation.hpp"
#include <algorithm>
#include <stdexcept>

namespace vecto::core {
std::array<bool,4> physics_walls(const PhysicsDefinition& definition,double frame) {
  auto walls=definition.world.walls;
  for(std::size_t i=0;i<walls.size();++i)if(const auto& track=definition.wall_tracks[i])
    if(const auto value=sample_track(*track,frame)) {
      const auto* on=std::get_if<bool>(&*value);
      if(!on)throw std::runtime_error("Invalid animated physics wall");
      walls[i]=*on;
    }
  return walls;
}

void Box2dWalls::create(b2WorldId world,const PhysicsDefinition& definition) {
  source_={};source_.intent.mode=RigidBodyMode::static_body;bodies_.fill(b2_nullBodyId);
  // Without an artboard extent (a bare solver definition) there is nothing to wall in.
  if(!(definition.board_width>0&&definition.board_height>0))return;
  const double units=definition.world.units_per_meter;
  const Point origin=definition.world.origin;
  // Box2D metres, y up: the artboard spans [left,right] x [bottom,top].
  const double left=-origin.x/units,right=(definition.board_width-origin.x)/units;
  const double top=origin.y/units,bottom=(origin.y-definition.board_height)/units;
  const double width=right-left,height=top-bottom;
  // Thin enough that offstage art near an edge rarely starts inside a wall;
  // continuous collision keeps fast bodies from tunnelling through.
  const double thickness=std::max(.1*std::min(width,height),.05);
  const std::array<std::array<double,4>,4> boxes{{
      {left-thickness*.5,(top+bottom)*.5,thickness*.5,height*.5+thickness},
      {(left+right)*.5,top+thickness*.5,width*.5+thickness,thickness*.5},
      {right+thickness*.5,(top+bottom)*.5,thickness*.5,height*.5+thickness},
      {(left+right)*.5,bottom-thickness*.5,width*.5+thickness,thickness*.5}}};
  on_=physics_walls(definition,definition.world.start_frame);
  for(std::size_t i=0;i<boxes.size();++i) {
    const auto& [x,y,half_width,half_height]=boxes[i];
    auto body=b2DefaultBodyDef();body.type=b2_staticBody;body.position={float(x),float(y)};
    body.isEnabled=on_[i];
    bodies_[i]=b2CreateBody(world,&body);
    auto shape=b2DefaultShapeDef();
    shape.material.friction=float(source_.intent.friction);shape.material.restitution=float(source_.intent.restitution);
    // Every collision category meets the walls; a wall's own switch turns it off.
    shape.filter.categoryBits=0xFFFF;shape.filter.maskBits=0xFFFF;
    shape.userData=&source_;
    const auto box=b2MakeBox(float(half_width),float(half_height));
    b2CreatePolygonShape(bodies_[i],&shape,&box);
  }
}

void Box2dWalls::update(const PhysicsDefinition& definition,double frame) {
  if(B2_IS_NULL(bodies_[0]))return;
  const auto walls=physics_walls(definition,frame);
  for(std::size_t i=0;i<walls.size();++i)if(walls[i]!=on_[i]) {
    if(walls[i])b2Body_Enable(bodies_[i]);else b2Body_Disable(bodies_[i]);
    on_[i]=walls[i];
  }
}
} // namespace vecto::core
