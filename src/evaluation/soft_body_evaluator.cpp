#include "vecto/core/physics_evaluation.hpp"
#include "vecto/core/particle_physics.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/primitive_frame.hpp"
#include "soft_body_compiler.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace vecto::core {
namespace {
CanonicalPath soft_body_source(const Document& doc,const Uuid& owner) {
  if(const auto* primitive=doc.find_primitive(owner))return make_primitive_path(artboard_sized_primitive(doc,*primitive));
  if(const auto* path=doc.find_path(owner))return evaluate_live_path_corners(*path);
  return {};
}
}
std::string soft_body_eligibility(const Document& doc,const Uuid& owner) {
  if(const auto* generator=doc.find_generate_modifier(owner);generator&&generator->kind==GenerateModifierKind::cloner) {
    const auto matrix=doc.world_matrix(owner);
    if(!generator->enabled)return "Soft Body Cloner is disabled";
    if(!matrix||!inverse(*matrix))return "Soft Body Cloner transform is singular";
    return {};
  }
  if(!doc.find_primitive(owner)&&!doc.find_path(owner))
    return "Soft Body needs a primitive, Curve or Cloner";
  if(const auto* primitive=doc.find_primitive(owner);primitive&&!soft_body_available(primitive->kind))
    return "Soft Body is not available for: "+std::string(primitive_kind_name(primitive->kind));
  const auto path=soft_body_source(doc,owner);
  const auto contours=std::ranges::count(path.elements,PathVerb::move,&PathElement::verb);
  if(contours==0)return "Soft Body needs source geometry";
  if(doc.physics.rope(owner))return "Remove Rope before adding Soft Body";
  if(const auto* object=doc.object_of(owner);object&&!object->children.empty())return "Soft Body source modifiers are unsupported";
  for(auto id=std::optional{owner};id&&!doc.find_artboard(*id);id=doc.parent_of(*id)) {
    if(doc.enabled_of(*id)==false)return "Soft Body or its ancestor is disabled";
    if(*id!=owner&&(!doc.find_group(*id)||doc.physics.rigid_body(*id)))return "Soft Body ancestors must be ordinary nonphysical Nulls";
    if(const auto* parent=doc.object_of(*id))for(const auto& child:parent->children)
      if(doc.find_bend(child)||doc.find_generate_modifier(child))return "Post-simulation geometry modifiers are unsupported";
    for(const auto& t:doc.raw_only_animation_tracks())if(t.owner==*id&&t.enabled&&!t.keys.empty()) {
      if(t.property.starts_with("appearance.")||t.property==kBaseFillColor||t.property==kBaseStrokeColor)continue;
      if(*id==owner&&(soft_body_number(t.property)||t.property=="physics.gravity_scale"))continue;
      return "Animated Soft Body rest geometry and transforms are unsupported; animate material or gravity instead";
    }
  }
  const auto* board=doc.owning_artboard(owner);const auto matrix=doc.world_matrix(owner);
  if(!board||!matrix||!inverse(*matrix)||!inverse(affine_from(board->transform)))return "Soft Body transform is singular";
  return {};
}
void append_soft_body_physics(const Document& authored,const Document& sampled,PhysicsDefinition& def,
    std::string& warning,std::stop_token stop) {
  const auto* board=sampled.find_artboard(def.world.artboard);if(!board)return;
  const auto board_inverse=inverse(affine_from(board->transform));if(!board_inverse)return;
  for(const auto& tag:sampled.physics.rigid_bodies()) {
    if(particle_physics_source(sampled,tag.owner))continue;
    if(!tag.enabled||tag.collision_shape!=CollisionShapeMode::soft_body||sampled.owning_artboard(tag.owner)!=board)continue;
    if(const auto* generator=sampled.find_generate_modifier(tag.owner);generator&&generator->kind==GenerateModifierKind::cloner)continue;
    try {
      const auto reason=soft_body_eligibility(authored,tag.owner);if(!reason.empty())throw std::runtime_error(reason);
      auto path=soft_body_source(sampled,tag.owner);
      const bool open=std::ranges::count(path.elements,PathVerb::move,&PathElement::verb)!=
          std::ranges::count(path.elements,PathVerb::close,&PathElement::verb);
      auto skin=path;
      if(open) {
        double width{};StrokeCap cap=StrokeCap::round;StrokeJoin join=StrokeJoin::miter;double miter=4;
        for(const auto& entry:resolve_appearance(sampled,tag.owner))if(entry.kind==AppearanceEntryKind::stroke&&entry.stroke_width>width) {
          width=entry.stroke_width;cap=entry.stroke_cap;join=entry.stroke_join;miter=entry.miter_limit;
        }
        if(width<=0)width=3;
        const auto outline=expand_canonical_stroke(path,width,cap,join,miter);
        if(outline.elements.empty())throw std::runtime_error("Soft Body stroke outline could not be resolved");
        path=outline;
      }
      const auto matrix=compose(*board_inverse,*sampled.world_matrix(tag.owner));
      const auto transform=[&](CanonicalPath& geometry){for(auto& e:geometry.elements) {
        const int count=e.verb==PathVerb::cubic?3:e.verb==PathVerb::quadratic?2:e.verb==PathVerb::close?0:1;
        for(int i=0;i<count;++i)e.points[i]=transform_point(matrix,e.points[i]);
      }};
      transform(path);if(open)transform(skin);
      PhysicsDefinition::SoftBody soft;soft.owner=tag.owner;
      soft.mesh=geometry::build_soft_body_mesh(path,tag.collision_tolerance,tag.soft_resolution,stop);
      if(open)geometry::bind_soft_body_path(soft.mesh,skin,tag.collision_tolerance,stop);
      append_soft_body_instance(authored,tag,std::move(soft),matrix,def,stop);
    } catch(const std::exception& e) {
      if(!warning.empty())warning+='\n';
      warning+=std::string(sampled.name_of(tag.owner))+": "+e.what();
    }
  }
}
CanonicalPath reconstruct_soft_body(const PhysicsDefinition::SoftBody& soft,const PhysicsPoseLookup& poses,
    const AffineTransform& to_local,std::optional<std::size_t> part) {
  if(part&&*part>=soft.parts.size())return {};
  CanonicalPath path;path.fill_rule=(part?soft.parts[*part].even_odd:soft.mesh.even_odd)?FillRule::even_odd:FillRule::non_zero;
  double minx{},miny{},maxx{},maxy{};
  std::vector<Point> nodes;nodes.reserve(soft.bodies.size());
  for(const auto& body:soft.bodies) {
    const auto found=poses.find(body.text());if(found==poses.end())return {};
    const auto& matrix=found->second->artboard_matrix;
    nodes.push_back(transform_point(to_local,{matrix.tx,matrix.ty}));
  }
  const auto append=[&](Point p,bool move) {
    if(path.elements.empty()){minx=maxx=p.x;miny=maxy=p.y;}
    else{minx=std::min(minx,p.x);maxx=std::max(maxx,p.x);miny=std::min(miny,p.y);maxy=std::max(maxy,p.y);}
    path.elements.push_back({move?PathVerb::move:PathVerb::line,{p,{},{}}});
  };
  if(!soft.mesh.skin.empty()) {
    const auto first=part?soft.parts[*part].first_contour:0;
    const auto end=part?soft.parts[*part].contour_end:soft.mesh.skin.size();
    if(end>soft.mesh.skin.size())return {};
    for(auto index=first;index<end;++index) {
      const auto& contour=soft.mesh.skin[index];
      bool move=true;
      for(const auto& binding:contour.points) {
        Point p{};
        for(std::size_t k=0;k<3;++k){const auto n=nodes[binding.nodes[k]];p.x+=n.x*binding.weights[k];p.y+=n.y*binding.weights[k];}
        append(p,move);move=false;
      }
      if(contour.closed)path.elements.push_back({PathVerb::close,{}});
    }
  } else {
    std::size_t begin{};
    for(const auto end:soft.mesh.boundary_ends) {
      for(auto n=begin;n<end;++n)append(nodes[soft.mesh.boundary[n]],n==begin);
      path.elements.push_back({PathVerb::close,{}});begin=end;
    }
  }
  path.bounds={minx,miny,maxx-minx,maxy-miny};return path;
}
}
