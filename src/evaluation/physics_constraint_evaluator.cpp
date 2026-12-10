#include "vecto/core/physics_evaluation.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <cmath>
#include <set>

namespace vecto::core {
std::string hinge_diagnostic(const Document& doc,const PhysicsConstraintIntent& c) {
  if(c.cloner) {
    if(!doc.find_generate_modifier(*c.cloner))return "Choose a live Cloner";
    if(!c.outgoing_role||!c.incoming_role)return "Choose outgoing and incoming attachment roles";
    return {};
  }
  if(c.version<1||c.version>4)return "Unsupported constraint version; disabled";
  if(!c.enabled)return {};
  if(c.a.owner==c.b.owner)return "Same-body or World-to-World endpoints have no degree of freedom";
  const auto* board=doc.owning_artboard(c.id);if(!board)return "Missing constraint artboard";
  std::string reason;
  const auto a=resolve_attachment(doc,board->id,c.a,reason),b=resolve_attachment(doc,board->id,c.b,reason);
  if(!a||!b)return reason;
  const auto* ba=c.a.owner?doc.physics.rigid_body(*c.a.owner):nullptr;
  const auto* bb=c.b.owner?doc.physics.rigid_body(*c.b.owner):nullptr;
  if((!ba||ba->mode!=RigidBodyMode::dynamic)&&(!bb||bb->mode!=RigidBodyMode::dynamic))
    return "At least one endpoint must be Dynamic";
  for(const auto& other:doc.physics.physics_constraints())if(other.id!=c.id&&other.enabled&&
      ((other.a.owner==c.a.owner&&other.b.owner==c.b.owner)||
       (other.b.owner==c.a.owner&&other.a.owner==c.b.owner)))
    return "Duplicate pair is overconstrained; only the first constraint is simulated";
  if(c.settings.kind==ConstraintKind::hinge&&std::hypot(a->x-b->x,a->y-b->y)>.01)return "Separated anchors: keep them or Use A as common pivot";
  return {};
}
std::optional<Point> resolve_attachment(const Document& doc,const Uuid& artboard,
    const AttachmentReference& ref,std::string& diagnostic) {
  const auto fail=[&](std::string reason)->std::optional<Point>{diagnostic=std::move(reason);return {};};
  if(!ref.owner) return ref.offset;
  const auto* owner=doc.object_of(*ref.owner);
  const auto* board=doc.owning_artboard(*ref.owner);
  if(!owner || !board) return fail("Missing endpoint owner");
  if(board->id!=artboard) return fail("Endpoints must belong to the same artboard");
  const auto* body=doc.physics.rigid_body(*ref.owner);
  if(!body || !body->enabled) return fail("Endpoint Rigid Body is missing, disabled or baked");
  const auto problem=physics_eligibility(doc,*ref.owner);
  if(!problem.empty()) return fail(problem);
  return attachment_position(doc,artboard,ref,diagnostic);
}
std::optional<Point> attachment_position(const Document& doc,const Uuid& artboard,
    const AttachmentReference& ref,std::string& diagnostic) {
  const auto fail=[&](std::string reason)->std::optional<Point>{diagnostic=std::move(reason);return {};};
  if(!ref.owner)return ref.offset;
  const auto* owner=doc.object_of(*ref.owner);const auto* board=doc.find_artboard(artboard);
  if(!owner||!board)return fail("Missing endpoint owner or artboard");
  Point local=ref.offset;
  if(!ref.tag && !ref.location && ref.use_object_pivot) {
    local.x+=owner->transform.origin.x;local.y+=owner->transform.origin.y;
  }
  if(ref.location) {
    const auto* null=doc.find_group(*ref.location);if(!null||!null->children.empty())return fail("Attachment location needs an empty Null");
    auto parent=null->parent;while(parent&&parent!=ref.owner)parent=doc.parent_of(*parent);
    if(!parent)return fail("Attachment null must belong to its endpoint object");
    const auto ownerMatrix=doc.world_matrix(*ref.owner),nullMatrix=doc.world_matrix(*ref.location);
    if(!ownerMatrix||!nullMatrix||!inverse(*ownerMatrix))return fail("Attachment transform is singular");
    const auto p=transform_point(compose(*inverse(*ownerMatrix),*nullMatrix),null->transform.origin);
    local.x+=p.x;local.y+=p.y;
  }
  if(ref.tag) {
    const auto* path=doc.find_path(*ref.owner);
    if(!path) return fail("Tagged pivots require an authored closed Curve");
    const auto tag=std::ranges::find(path->point_selection_tags,*ref.tag,&PointSelectionTag::id);
    if(tag==path->point_selection_tags.end()) return fail("Missing point selection tag");
    if(tag->members.empty()) return fail("Endpoint point selection is empty");
    if(ref.reduction==AttachmentReduction::single && tag->members.size()!=1)
      return fail("Legacy single-point attachment: pick this selection set again to use its average");
    Point sum{};std::size_t count{};
    for(const auto& contour:path->contours) for(const auto& anchor:contour.anchors)
      if(tag->contains(anchor.id)) {sum.x+=anchor.position.x;sum.y+=anchor.position.y;++count;}
    if(count!=tag->members.size()) return fail("A referenced anchor is missing");
    local.x+=sum.x/count;local.y+=sum.y/count;
  }
  const auto board_inverse=inverse(affine_from(board->transform));
  const auto matrix=doc.world_matrix(*ref.owner);
  if(!board_inverse || !matrix) return fail("Endpoint transform is singular");
  return transform_point(compose(*board_inverse,*matrix),local);
}
void append_physics_hinges(const Document& doc,PhysicsDefinition& definition,std::string& warning) {
  std::set<std::pair<std::string,std::string>> pairs;
  std::vector<const PhysicsConstraintIntent*> ordered;
  for(const auto& c:doc.physics.physics_constraints()) ordered.push_back(&c);
  std::ranges::sort(ordered,{},[](const auto* c){return c->id.text();});
  for(const auto* ptr:ordered) {
    const auto& c=*ptr;const auto* board=doc.owning_artboard(c.id);
    if(c.cloner)continue;
    if(!board || board->id!=definition.world.artboard) continue;
    const auto report=[&](const std::string& reason){if(!warning.empty())warning+='\n';warning+=c.name+": "+reason;};
    if(c.version<1||c.version>4) {report("Unsupported constraint version; disabled");continue;}
    if(!c.enabled) continue;
    auto parent=c.parent;bool enabled=true;
    while(parent) {if(!doc.enabled_of(*parent).value_or(false)) enabled=false;parent=doc.parent_of(*parent);}
    if(!enabled) continue;
    if(c.a.owner==c.b.owner) {report("Same-body or World-to-World constraint has no degree of freedom");continue;}
    std::string reason;
    const auto a=resolve_attachment(doc,board->id,c.a,reason);
    const auto b=resolve_attachment(doc,board->id,c.b,reason);
    if(!a || !b) {report(reason);continue;}
    const auto body=[&](const std::optional<Uuid>& owner)->const CollisionBody* {
      if(!owner)return nullptr;
      const auto found=std::ranges::find_if(definition.bodies,[&](const auto& v){return v.intent.owner==*owner;});
      return found==definition.bodies.end()?nullptr:&*found;
    };
    const auto* ba=body(c.a.owner);const auto* bb=body(c.b.owner);
    if(c.settings.kind==ConstraintKind::target_spring&&(!ba||ba->intent.mode!=RigidBodyMode::dynamic||c.b.owner)) {
      report("Target Spring requires Dynamic A and World B");continue;
    }
    if((c.a.owner&&!ba)||(c.b.owner&&!bb)) {report("Endpoint collider could not be built");continue;}
    if((!ba||ba->intent.mode!=RigidBodyMode::dynamic)&&(!bb||bb->intent.mode!=RigidBodyMode::dynamic)) {
      report("A constraint requires at least one Dynamic body");continue;
    }
    auto names=std::pair{c.a.owner?c.a.owner->text():std::string{},c.b.owner?c.b.owner->text():std::string{}};
    if(names.second<names.first)std::swap(names.first,names.second);
    if(!pairs.insert(names).second) {report("Duplicate body pair is overconstrained; constraint omitted");continue;}
    if(c.settings.kind==ConstraintKind::hinge&&std::hypot(a->x-b->x,a->y-b->y)>.01)
      report("Anchors are separated; Keep anchors lets the solver pull them together, or Use A as common pivot");
    auto settings=c.settings;
    if(c.a.owner) {
      const double angle=std::atan2(ba->initial.b,ba->initial.a);
      settings.axis={std::cos(angle)*c.settings.axis.x-std::sin(angle)*c.settings.axis.y,
          std::sin(angle)*c.settings.axis.x+std::cos(angle)*c.settings.axis.y};
    }
    const double length=std::hypot(settings.axis.x,settings.axis.y);
    settings.axis.x/=length;settings.axis.y/=length;
    settings.frequency=std::min(settings.frequency,definition.world.tick_rate/4.0);
    settings.angular_frequency=std::min(settings.angular_frequency,definition.world.tick_rate/4.0);
    definition.hinges.push_back({c.id,c.a.owner,c.b.owner,*a,*b,c.limits_enabled,c.collide_connected,c.lower_angle,c.upper_angle,0,0,settings,c.motor});
  }
}
} // namespace vecto::core
