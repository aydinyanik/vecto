#include "vecto/core/document.hpp"
#include "vecto/core/physics_evaluation.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/physics_motor.hpp"
#include "vecto/core/physics_constraint_channels.hpp"
#include "vecto/core/rope.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
bool PhysicsFamily::release_hinge_owners(const std::vector<Uuid>& erased) {
  const auto removed=[&](const Uuid& id){return std::ranges::find(erased,id)!=erased.end();};
  std::vector<std::pair<AttachmentReference*,Point>> changes;
  std::vector<std::pair<Uuid,FrameDocument>> sources;
  for(auto& c:doc().physics_constraints_) {
    if(removed(c.id))continue;
    for(auto* e:{&c.a,&c.b})if(e->owner&&removed(*e->owner)) {
      const auto* board=doc().owning_artboard(c.id);if(!board)return false;
      auto sampled=std::ranges::find(sources,board->id,&std::pair<Uuid,FrameDocument>::first);
      if(sampled==sources.end()) {
        const auto* world=physics_world(board->id);
        sources.emplace_back(board->id,sampled_document_at_frame(physics_source_document(),world?world->start_frame:0,0,{}));
        sampled=std::prev(sources.end());
      }
      const Document& source=sampled->second;
      std::string reason;auto point=attachment_position(source,board->id,*e,reason);
      if(!point) { // An empty set has no attachment; use its object's pivot.
        auto pivot=*e;pivot.tag.reset();pivot.offset={};pivot.use_object_pivot=true;
        point=attachment_position(source,board->id,pivot,reason);
      }
      if(!point||std::abs(point->x)>1e6||std::abs(point->y)>1e6)return false;
      changes.push_back({e,*point});
    }
  }
  for(const auto& [ref,point]:changes) {*ref=AttachmentReference{};ref->offset=point;}
  for(auto& c:doc().physics_constraints_)for(auto* e:{&c.a,&c.b})if(e->location&&removed(*e->location)) {
    e->location.reset();e->offset={};e->use_object_pivot=true;
  }
  return true;
}
std::string_view constraint_name(ConstraintKind kind) noexcept {
  switch(kind) {
    case ConstraintKind::hinge:return "Hinge";
    case ConstraintKind::distance:return "Distance";
    case ConstraintKind::spring:return "Spring";
    case ConstraintKind::tether:return "Tether";
    case ConstraintKind::slider:return "Slider";
    case ConstraintKind::weld:return "Weld";
    case ConstraintKind::suspension:return "Suspension";
    case ConstraintKind::target_spring:return "Target Spring";
  }
  return {};
}
bool valid_constraint_settings(const ConstraintSettings& s) noexcept {
  const auto range=[](double v,double lo,double hi){return std::isfinite(v)&&v>=lo&&v<=hi;};
  return !constraint_name(s.kind).empty()&&range(s.rest_length,.01,1000)&&range(s.maximum_length,.01,1000)&&
      range(s.axis.x,-1,1)&&range(s.axis.y,-1,1)&&std::hypot(s.axis.x,s.axis.y)>1e-9&&
      range(s.lower_translation,-1000,1000)&&range(s.upper_translation,-1000,1000)&&s.lower_translation<=s.upper_translation&&
      range(s.frequency,.1,30)&&range(s.angular_frequency,.1,30)&&range(s.damping,0,2)&&range(s.angular_damping,0,2);
}
bool valid_constraint(const PhysicsConstraintIntent& value) noexcept {
  if(value.version<4&&(value.target!=TargetSpringSettings{}||value.breakage!=ConstraintBreakSettings{}||!value.fields.empty()))return false;
  if(value.settings.kind==ConstraintKind::target_spring&&(value.version<4||value.b.owner))return false;
  for(auto p:kConstraintNumbers)if(const auto* n=constraint_number(value,p)) {
    const auto [lo,hi]=constraint_range(p);if(!std::isfinite(*n)||*n<lo||*n>hi)return false;
  }
  if(!valid_field_layers(value.fields))return false;
  if(value.version<3&&value.motor!=MotorSettings{})return false;
  if(value.motor.mode!=MotorMode::off&&value.motor.mode!=MotorMode::speed&&value.motor.mode!=MotorMode::target)return false;
  if(value.motor.mode!=MotorMode::off&&(!supports_motor(value.settings.kind)||value.version<3))return false;
  if(value.settings.kind==ConstraintKind::suspension&&value.version<3)return false;
  for(auto property:kMotorProperties) {
    const double number=*motor_number(value.motor,property);const auto [low,high]=motor_range(value.settings.kind,property);
    if(!std::isfinite(number)||number<low||number>high)return false;
  }
  if(!valid_constraint_settings(value.settings)||
      (value.version==1&&value.settings.kind!=ConstraintKind::hinge))return false;
  for(const auto* id:{&value.cloner,&value.outgoing_role,&value.incoming_role})
    if(*id&&!is_uuid_v7((*id)->text()))return false;
  const auto& t=value.transform;
  for(double n:{t.position.x,t.position.y,t.rotation,t.scale.x,t.scale.y,t.origin.x,t.origin.y,value.opacity})
    if(!std::isfinite(n))return false;
  if(value.opacity<0||value.opacity>1)return false;
  if(t.affine&&!std::ranges::all_of(*t.affine,[](double n){return std::isfinite(n);}))return false;
  for (const auto* e : {&value.a, &value.b}) {
    if(e->location&&(!e->owner||e->tag||!is_uuid_v7(e->location->text())))return false;
    if ((e->owner && !is_uuid_v7(e->owner->text())) ||
        (e->tag && (!e->owner || !is_uuid_v7(e->tag->text()))) ||
        (e->reduction != AttachmentReduction::single && e->reduction != AttachmentReduction::centroid) ||
        !std::isfinite(e->offset.x) || !std::isfinite(e->offset.y) ||
        std::abs(e->offset.x)>1e6 || std::abs(e->offset.y)>1e6) return false;
  }
  return value.version > 0 && (value.version <= 4 || !value.enabled) &&
      std::isfinite(value.lower_angle) && std::isfinite(value.upper_angle) &&
      value.lower_angle >= -178 && value.upper_angle <= 178 &&
      value.lower_angle <= value.upper_angle;
}
const std::vector<PhysicsConstraintIntent>& PhysicsFamily::physics_constraints() const noexcept { return doc().physics_constraints_; }
const PhysicsConstraintIntent* PhysicsFamily::find_physics_constraint(const Uuid& id) const noexcept {
  return doc().indexed(doc().physics_constraints_, id);
}
bool PhysicsFamily::valid_constraint_worlds() const noexcept {
  for(const auto& r:doc().ropes_)if(r.enabled)for(const auto& a:r.attachments)if(a.target.owner) {
    const auto* board=doc().owning_artboard(r.owner);const auto* other=doc().owning_artboard(*a.target.owner);
    if(board&&other&&board!=other)return false;
  }
  for (const auto& c:doc().physics_constraints_) {
    if (!c.enabled) continue;
    const auto* board=doc().owning_artboard(c.id);
    for(const auto& a:c.fields)if(const auto* other=doc().owning_artboard(a.field_id);board&&other&&board!=other)return false;
    if(c.cloner) {const auto* other=doc().owning_artboard(*c.cloner);if(board&&other&&board->id!=other->id)return false;}
    for (const auto* e:{&c.a,&c.b}) if(e->owner) {
      const auto* other=doc().owning_artboard(*e->owner);
      if(board && other && board->id!=other->id) return false;
    }
  }
  return true;
}
Uuid PhysicsFamily::create_physics_constraint(const HierarchyTarget& target, PhysicsConstraintIntent value) {
  const auto* board=doc().find_artboard(target.artboard);
  if (!board || board->locks.contains(LockScope::hierarchy) ||
      (target.parent && (doc().find_instance(*target.parent) || doc().effective_lock(*target.parent,LockScope::hierarchy,true))) ||
      !valid_constraint(value)) return {};
  value.id=make_uuid_v7(); value.parent.reset(); value.children.clear();
  doc().append(doc().physics_constraints_, value);
  if(!doc().attach(value.id,target)) {doc().pop_back(doc().physics_constraints_);return {};}
  if(!valid_constraint_worlds()) {doc().detach(value.id);doc().pop_back(doc().physics_constraints_);return {};}
  doc().mark_changed({value.id},true); return value.id;
}
bool PhysicsFamily::replace_physics_constraint(PhysicsConstraintIntent value) {
  auto* old = doc().mutable_find<PhysicsConstraintIntent>(value.id);
  if(!old || old->parent!=value.parent || old->children!=value.children || !valid_constraint(value) ||
      doc().effective_lock(value.id,LockScope::transform)) return false;
  if (*old==value) return true;
  const auto backup=*old;
  *old=value;
  if(!valid_constraint_worlds()) {*old=backup;return false;}
  doc().mark_changed({value.id},false); return true;
}
} // namespace vecto::core
