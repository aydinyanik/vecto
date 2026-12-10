#include "vecto/core/physics_evaluation.hpp"
#include "vecto/core/particle_physics.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/rope.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "rope_loom_pin_input.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>
#include <stdexcept>
#include <unordered_map>
#include <functional>
namespace vecto::core {
namespace {
Point mix(Point a,Point b,double t=.5){return {a.x+(b.x-a.x)*t,a.y+(b.y-a.y)*t};}
double length(Point a,Point b){return std::hypot(a.x-b.x,a.y-b.y);}
double chord_distance(Point p,Point a,Point b) {
  const double dx=b.x-a.x,dy=b.y-a.y,s=dx*dx+dy*dy;
  return length(p,mix(a,b,s?std::clamp(((p.x-a.x)*dx+(p.y-a.y)*dy)/s,0.,1.):0.));
}
void subdivide(Point a,Point b,Point c,Point d,const RopeIntent& r,std::vector<Point>& points,
    std::vector<double>& parameters,double t0,double t1,int depth,std::stop_token stop) {
  if(stop.stop_requested())throw std::runtime_error("Rope construction cancelled");
  if(points.size()>256||depth>24)throw std::runtime_error("Rope exceeds 256 segments; increase Max segment length or Sampling error");
  const double polygon=length(a,b)+length(b,c)+length(c,d);
  if(polygon<=r.segment_length&&std::max(chord_distance(b,a,d),chord_distance(c,a,d))<=r.chord_error) {points.push_back(d);parameters.push_back(t1);return;}
  const auto ab=mix(a,b),bc=mix(b,c),cd=mix(c,d),abc=mix(ab,bc),bcd=mix(bc,cd),middle=mix(abc,bcd);
  const double tm=(t0+t1)*.5;
  subdivide(a,ab,abc,middle,r,points,parameters,t0,tm,depth+1,stop);subdivide(middle,bcd,cd,d,r,points,parameters,tm,t1,depth+1,stop);
}
double arc_length(Point a,Point b,Point c,Point d,double t0,double t1) {
  constexpr std::array x{0.,-.5384693101056831,.5384693101056831,-.906179845938664,.906179845938664};
  constexpr std::array w{.5688888888888889,.4786286704993665,.4786286704993665,.2369268850561891,.2369268850561891};
  double sum{};
  for(std::size_t i=0;i<x.size();++i){const double t=(t0+t1)*.5+x[i]*(t1-t0)*.5,s=1-t;
    sum+=w[i]*3*std::hypot(s*s*(b.x-a.x)+2*s*t*(c.x-b.x)+t*t*(d.x-c.x),s*s*(b.y-a.y)+2*s*t*(c.y-b.y)+t*t*(d.y-c.y));}
  return sum*(t1-t0)*.5;
}
#include "rope_attachments.inc"
}
std::string rope_eligibility(const Document& doc,const RopeIntent& rope) {
  if(rope.version!=1)return "Unsupported Rope version; simulation disabled";
  const auto* p=doc.find_path(rope.owner);
  const auto* g=doc.find_generate_modifier(rope.owner);
  const bool loom=g&&g->kind==GenerateModifierKind::point_loom;
  if(!compatible_rope_owner(doc,rope)||(!loom&&(!p||p->contours.size()!=1||p->contours[0].closed||p->contours[0].anchors.size()<2)))
    return "Rope needs one open Curve with at least two anchors, or a Point Loom";
  if(doc.physics.rigid_body(rope.owner))return "Remove Rigid Body before adding Rope";
  if(p&&!p->children.empty())return "Rope source modifiers are not supported yet";
  if(p)for(const auto& a:p->contours[0].anchors)if(a.corner_radius&&*a.corner_radius>0)return "Live corners on Rope sources are not supported yet";
  for(auto id=std::optional{rope.owner};id&&!doc.find_artboard(*id);id=doc.parent_of(*id)) {
    if(doc.enabled_of(*id)==false&&!doc.physics.find_physics_force(*id))return "Rope or its ancestor is disabled";
    if(*id!=rope.owner&&((!doc.find_group(*id)&&!doc.physics.find_physics_force(*id))||doc.physics.rigid_body(*id)))return "Rope ancestors must be ordinary nonphysical Nulls or Forces";
    if(!(loom&&*id==rope.owner))if(const auto* parent=doc.object_of(*id))for(const auto& child:parent->children)
      if(child!=rope.owner&&(doc.find_bend(child)||doc.find_generate_modifier(child)))return "Procedural Rope modification is not supported yet";
    for(const auto& t:doc.raw_only_animation_tracks())if(t.owner==*id&&t.enabled&&!t.keys.empty()&&t.property.starts_with("transform."))
      return "Animated Rope transforms are not supported yet";
  }
  const auto* board=doc.owning_artboard(rope.owner);const auto matrix=doc.world_matrix(rope.owner);
  if(!board||!matrix||!inverse(*matrix)||!inverse(affine_from(board->transform)))return "Rope transform is singular";
  return {};
}
std::optional<double> rope_stroke_diameter(const Document& doc,const Uuid& owner) {
  const auto* board=doc.owning_artboard(owner);const auto world=doc.world_matrix(owner);
  if(!board||!world||!inverse(affine_from(board->transform)))return {};
  const auto m=compose(*inverse(affine_from(board->transform)),*world);
  const double sx=std::hypot(m.a,m.b),sy=std::hypot(m.c,m.d);
  if(sx<1e-9||std::abs(sx-sy)>1e-8*std::max(sx,sy)||std::abs(m.a*m.c+m.b*m.d)>1e-8*sx*sy)return {};
  std::optional<double> width;
  for(const auto& e:resolve_appearance(doc,owner))if(e.kind==AppearanceEntryKind::stroke&&e.opacity>0) {
    const auto* path=doc.find_path(owner);
    if(width||e.brush_family!=BrushFamily::none||!e.stroke_width_profile.empty()||(path&&!path->pressure_profile.empty()&&e.stroke_pressure_influence>0)||e.stroke_alignment!=StrokeAlignment::center)return {};
    width=e.stroke_width*sx;
  }
  return width;
}
void append_rope_physics(const Document& doc,PhysicsDefinition& def,std::string& warning,std::stop_token stop) {
  const auto* board=doc.find_artboard(def.world.artboard);if(!board)return;
  const auto inv=inverse(affine_from(board->transform));if(!inv)return;
  const auto report=[&](const RopeIntent& r,const std::string& text){if(!warning.empty())warning+='\n';warning+=std::string(doc.name_of(r.owner))+": "+text;};
  std::optional<std::vector<DrawItem>> loom_items;
  bool pin_input_prepared=false;
  for(const auto& r:doc.physics.ropes()) {
    if(particle_physics_source(doc,r.owner))continue;
    if(!r.enabled||doc.owning_artboard(r.owner)!=board)continue;
    const auto reason=rope_eligibility(doc,r);if(!reason.empty()){report(r,reason);continue;}
    const auto body_begin=def.bodies.size(),hinge_begin=def.hinges.size(),rope_begin=def.ropes.size();
    try {
      std::vector<std::pair<PathIntent,std::optional<std::uint32_t>>> sources;
      if(const auto* path=doc.find_path(r.owner))sources.emplace_back(*path,std::nullopt);
      else {
        if(!pin_input_prepared){def.loom_pin_input=loom_pin_input(doc,board->id);pin_input_prepared=true;}
        if(!loom_items)loom_items=evaluate_loom_rope_sources(doc,board->id);
        for(const auto& item:*loom_items)if(item.source==r.owner)
          sources.emplace_back(loom_rope_path(item,*inverse(*doc.world_matrix(r.owner)),r),item.loom_strand);
        if(sources.empty())throw std::runtime_error("Point Loom has no generated open strands to simulate");
      }
      for(const auto& [path,strand]:sources) {
      PhysicsDefinition::Rope rope;rope.owner=r.owner;rope.loom_strand=strand;rope.smoothing=std::min(r.smoothing,r.diameter*.1);
      rope.stretchiness=r.stretchiness;
      if(const auto* track=doc.find_raw_only_animation_track(r.owner,kRopeStretchiness);track&&track->enabled)
        rope.stretchiness_track=*track;
      const auto identity=rope.geometry_key(),joint_key=r.id.text()+(strand?"/loom/"+std::to_string(*strand):"");
      const auto matrix=compose(*inv,*doc.world_matrix(r.owner));
      const auto& contour=path.contours[0];
      std::set<std::string> pins;
      auto pin_tags=r.pin_tags;for(const auto& output:r.pin_outputs)pin_tags.push_back(Uuid{output});
      for(const auto& tag:pin_tags) {
        const auto it=std::ranges::find(path.point_selection_tags,tag,&PointSelectionTag::id);
        if(it==path.point_selection_tags.end()){report(r,"Pin set was deleted; assignment is inactive");continue;}
        if(it->members.empty())report(r,"Pin set is empty: "+it->name);
        for(const auto& member:it->members)pins.insert(member.text());
      }
      std::vector<std::size_t> anchors{0};
      rope.rest.push_back(transform_point(matrix,contour.anchors[0].position));
      for(std::size_t i=1;i<contour.anchors.size();++i) {
        const auto& a=contour.anchors[i-1];const auto& b=contour.anchors[i];
        const auto pa=transform_point(matrix,a.position),pb=transform_point(matrix,b.position);
        const auto ca=transform_point(matrix,{a.position.x+a.outgoing.value_or(Point{}).x,a.position.y+a.outgoing.value_or(Point{}).y});
        const auto cb=transform_point(matrix,{b.position.x+b.incoming.value_or(Point{}).x,b.position.y+b.incoming.value_or(Point{}).y});
        std::vector<double> parameters{0};
        subdivide(pa,ca,cb,pb,r,rope.rest,parameters,0,1,0,stop);anchors.push_back(rope.rest.size()-1);
        for(std::size_t j=1;j<parameters.size();++j)rope.intervals.push_back({contour.segments[i-1],parameters[j-1],parameters[j],arc_length(pa,ca,cb,pb,parameters[j-1],parameters[j])});
      }
      if(rope.rest.size()>257||def.bodies.size()+rope.rest.size()-1>2048)throw std::runtime_error("Rope exceeds segment or combined 2048-body budget");
      rope.pinned.assign(rope.rest.size(),false);
      for(std::size_t i=0;i<anchors.size();++i)rope.pinned[anchors[i]]=pins.contains(contour.anchors[i].id.text());
      if(std::ranges::count(rope.pinned,true)>256)throw std::runtime_error("Rope exceeds 256 pins");
      if(r.bend_frequency>std::min(30.,def.world.tick_rate/4.))throw std::runtime_error("Bend frequency exceeds tick-rate limit");
      const auto supports=rope_supports(doc,r,def,path,anchors,rope,[&](const auto& message){report(r,message);});
      rope.supported.resize(rope.rest.size());for(std::size_t i=0;i<supports.size();++i)rope.supported[i]=supports[i].has_value();
      std::vector<CollisionBody> bodies;std::vector<PhysicsHinge> hinges;
      const double units=def.world.units_per_meter,radius=r.diameter*.5;
      const auto material=[&](PhysicsHinge& joint,double represented_length) {
        joint.rope_material=def.ropes.size();joint.rope_axial_coefficient=r.mass_per_length/represented_length;
      };
      if(radius/units<.005||radius/units>1000)throw std::runtime_error("Rope diameter is outside metric limits; adjust physics units or diameter");
      double material_distance{};
      for(std::size_t i=1;i<rope.rest.size();++i) {
        const auto a=rope.rest[i-1],b=rope.rest[i];const double len=length(a,b);
        if(len/units<.005||len/units>1000)throw std::runtime_error("Rope has a zero or unsupported short segment; simplify the rest Curve or adjust sampling/units");
        CollisionBody body;body.rope=Uuid{identity};body.rope_self_collision=r.self_collision;body.occurrence=std::uint32_t(i-1);
        body.rope_material_begin=material_distance;material_distance+=rope.intervals[i-1].length;body.rope_material_end=material_distance;
        body.intent.owner=Uuid{identity+"/rope/"+std::to_string(i-1)};body.intent.id=body.intent.owner;
        body.intent.linear_damping=r.linear_damping;body.intent.angular_damping=r.angular_damping;
        body.intent.friction=r.friction;body.intent.restitution=r.restitution;
        const double lm=len/units,rm=radius/units;
        body.intent.density=r.mass_per_length*(rope.intervals[i-1].length/units)/(2*rm*lm+std::numbers::pi*rm*rm);
        if(body.intent.density<.001||body.intent.density>10000)throw std::runtime_error("Rope mass/diameter exceeds supported density");
        const auto center=mix(a,b);body.initial.tx=center.x;body.initial.ty=center.y;body.radius=radius;
        body.capsule=std::array{Point{a.x-center.x,a.y-center.y},Point{b.x-center.x,b.y-center.y}};
        rope.bodies.push_back(body.intent.owner);bodies.push_back(body);
      }
      for(std::size_t i=1;i<rope.rest.size()-1;++i)if(!rope.pinned[i]&&!(supports[i]&&supports[i]->before&&supports[i]->after)) {
        PhysicsHinge joint{Uuid{joint_key+"/joint/"+std::to_string(i)},rope.bodies[i-1],rope.bodies[i],rope.rest[i],rope.rest[i]};
        const double dual_length=(rope.intervals[i-1].length+rope.intervals[i].length)*.5/units;
        // EI calibrated by a pair of one-meter rods: I_reduced = mass_per_length / 24.
        joint.bend_stiffness=std::pow(2*std::numbers::pi*r.bend_frequency,2)*r.mass_per_length/(24*dual_length);
        joint.bend_damping=r.bend_damping;material(joint,dual_length);hinges.push_back(joint);
      }
      for(std::size_t i=0;i<supports.size();++i)if(const auto& s=supports[i]) {
        if(s->before){hinges.push_back({Uuid{joint_key+"/body-before/"+std::to_string(i)},rope.bodies[i-1],s->body,rope.rest[i],s->target});material(hinges.back(),rope.intervals[i-1].length*.5/units);}
        if(s->after){hinges.push_back({Uuid{joint_key+"/body-after/"+std::to_string(i)},rope.bodies[i],s->body,rope.rest[i],s->target});material(hinges.back(),rope.intervals[i].length*.5/units);}
      }
      // Animated Loom knots share a fixtureless kinematic support on both sides.
      // Ordinary Curve pins and static Loom pins retain exact World supports.
      for(std::size_t i=0;i<rope.rest.size();++i)if(rope.pinned[i]) {
        std::optional<Uuid> support;
        if(strand&&def.loom_pin_input.make_sampler) {
          const auto knot=std::ranges::find(anchors,i)-anchors.begin();
          CollisionBody pin;pin.intent.owner=Uuid{identity+"/pin/"+std::to_string(knot)};pin.intent.id=pin.intent.owner;
          pin.intent.mode=RigidBodyMode::kinematic;pin.initial.tx=rope.rest[i].x;pin.initial.ty=rope.rest[i].y;
          pin.loom_pin=CollisionBody::LoomPin{r.owner,*strand,std::uint32_t(knot),std::uint32_t(anchors.size())};
          support=pin.intent.owner;rope.moving_pins.push_back({i,*support});bodies.push_back(std::move(pin));
        }
        if(i){hinges.push_back({Uuid{joint_key+"/pin-before/"+std::to_string(i)},rope.bodies[i-1],support,rope.rest[i],rope.rest[i]});material(hinges.back(),rope.intervals[i-1].length*.5/units);}
        if(i<rope.bodies.size()){hinges.push_back({Uuid{joint_key+"/pin-after/"+std::to_string(i)},support,rope.bodies[i],rope.rest[i],rope.rest[i]});material(hinges.back(),rope.intervals[i].length*.5/units);}
      }
      if(def.hinges.size()+hinges.size()>2048)throw std::runtime_error("World exceeds 2048 hinge budget");
      if(def.bodies.size()+bodies.size()+(!def.hinges.empty()||!hinges.empty()?1:0)>2048)
        throw std::runtime_error("World exceeds 2048 bodies including the shared support ground");
      def.bodies.insert(def.bodies.end(),bodies.begin(),bodies.end());def.hinges.insert(def.hinges.end(),hinges.begin(),hinges.end());def.ropes.push_back(std::move(rope));
      }
    }catch(const std::exception& e){def.bodies.resize(body_begin);def.hinges.resize(hinge_begin);def.ropes.resize(rope_begin);report(r,e.what());}
  }
  if(std::ranges::none_of(def.bodies,[](const auto& b){return b.loom_pin.has_value();}))def.loom_pin_input={};
}
CanonicalPath reconstruct_rope(const PhysicsDefinition::Rope& rope,const std::vector<PhysicsPose>& poses,const AffineTransform& toLocal) {
  if(rope.bodies.empty()||rope.rest.size()!=rope.bodies.size()+1||rope.pinned.size()!=rope.rest.size())return {};
  // Compiler frames are ordered by owner. Search that immutable view directly
  // instead of allocating a full-world hash table once for every rope per frame.
  const auto key=[](const PhysicsPose& p)->std::string_view{return p.owner.text();};
  const bool ordered=std::ranges::is_sorted(poses,{},key);
  std::vector<Point> points(rope.rest.size());std::vector<int> counts(points.size());
  for(std::size_t i=0;i<rope.bodies.size();++i) {
    const auto it=ordered?std::ranges::lower_bound(poses,std::string_view(rope.bodies[i].text()),{},key):
        std::ranges::find(poses,rope.bodies[i],&PhysicsPose::owner);
    if(it==poses.end()||it->owner!=rope.bodies[i])return {};
    const auto center=mix(rope.rest[i],rope.rest[i+1]);
    for(std::size_t j=i;j<=i+1;++j) {
      const auto p=transform_point(it->artboard_matrix,{rope.rest[j].x-center.x,rope.rest[j].y-center.y});
      points[j].x+=p.x;points[j].y+=p.y;++counts[j];
    }
  }
  for(std::size_t i=0;i<points.size();++i)points[i]=rope.pinned[i]?rope.rest[i]:Point{points[i].x/counts[i],points[i].y/counts[i]};
  for(const auto& pin:rope.moving_pins) {
    const auto it=ordered?std::ranges::lower_bound(poses,std::string_view(pin.body.text()),{},key):
        std::ranges::find(poses,pin.body,&PhysicsPose::owner);
    if(pin.sample>=points.size()||it==poses.end()||it->owner!=pin.body)return {};
    points[pin.sample]={it->artboard_matrix.tx,it->artboard_matrix.ty};
  }
  CanonicalPath result;if(points.empty())return result;
  const auto add=[&](PathVerb verb,Point a,Point b=Point{}){result.elements.push_back({verb,{{transform_point(toLocal,a),transform_point(toLocal,b),{}}}});};
  add(PathVerb::move,points.front());
  for(std::size_t i=1;i+1<points.size();++i) {
    const double left=length(points[i-1],points[i]),right=length(points[i],points[i+1]);
    const double trim=std::min({rope.smoothing,left*.25,right*.25});
    if(rope.pinned[i]||(i<rope.supported.size()&&rope.supported[i])||trim<=0||left<1e-9||right<1e-9){add(PathVerb::line,points[i]);continue;}
    add(PathVerb::line,mix(points[i],points[i-1],trim/left));
    add(PathVerb::quadratic,points[i],mix(points[i],points[i+1],trim/right));
  }
  add(PathVerb::line,points.back());
  double minx=1e300,miny=1e300,maxx=-1e300,maxy=-1e300;
  for(const auto& p:points){const auto q=transform_point(toLocal,p);minx=std::min(minx,q.x);miny=std::min(miny,q.y);maxx=std::max(maxx,q.x);maxy=std::max(maxy,q.y);}
  result.bounds={minx,miny,maxx-minx,maxy-miny};return result;
}
}
