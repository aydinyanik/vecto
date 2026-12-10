#include "vecto/core/document.hpp"
#include "vecto/core/physics_constraint.hpp"
#include "vecto/core/rope.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/physics.hpp"
#include <algorithm>
#include <cmath>
namespace vecto::core {
bool valid_rope(const RopeIntent& rope) noexcept {
  if(rope.version==0 || (rope.settings_link && !is_uuid_v7(rope.settings_link->text())))return false;
  if(!std::ranges::all_of(kRopeNumbers,[&](const auto& f){const auto v=rope.*f.member;return std::isfinite(v)&&v>=f.low&&v<=f.high;}))return false;
  if(rope.pin_tags.size()+rope.pin_outputs.size()>256)return false;
  for(std::size_t i=0;i<rope.pin_outputs.size();++i) {
    const auto& key=rope.pin_outputs[i];
    if(key!="generated/result"&&key!="generated/first_and_last"&&key!="generated/all_points")return false;
    for(std::size_t j=0;j<i;++j)if(key==rope.pin_outputs[j])return false;
  }
  for(std::size_t i=0;i<rope.pin_tags.size();++i) {
    if(!is_uuid_v7(rope.pin_tags[i].text()))return false;
    for(std::size_t j=0;j<i;++j)if(rope.pin_tags[i]==rope.pin_tags[j])return false;
  }
  if(rope.attachments.size()>256)return false;
  std::vector<Uuid> ids;
  for(const auto& a:rope.attachments) {
    PhysicsConstraintIntent check;check.a=a.target;
    if(!valid_constraint(check)||!a.target.owner||!is_uuid_v7(a.id.text())||
        !is_uuid_v7(a.source_tag.text())||a.members.empty()||a.members.size()>256||
        (!a.each_member&&a.members.size()!=1)||std::ranges::find(ids,a.id)!=ids.end())return false;
    ids.push_back(a.id);std::vector<Uuid> anchors;
    for(const auto& m:a.members) {
      if(!is_uuid_v7(m.anchor.text())||(m.segment&&!is_uuid_v7(m.segment->text()))||
          !std::isfinite(m.target_offset.x)||!std::isfinite(m.target_offset.y)||
          std::abs(m.target_offset.x)>1e6||std::abs(m.target_offset.y)>1e6||
          std::ranges::find(anchors,m.anchor)!=anchors.end())return false;
      anchors.push_back(m.anchor);
    }
  }
  return true;
}
bool compatible_rope_owner(const Document& doc,const RopeIntent& rope) noexcept {
  if(doc.find_path(rope.owner))return rope.pin_outputs.empty();
  const auto* loom=doc.find_generate_modifier(rope.owner);
  return loom&&loom->kind==GenerateModifierKind::point_loom&&rope.pin_tags.empty()&&rope.attachments.empty();
}
const RopeIntent* PhysicsFamily::rope(const Uuid& owner) const noexcept {
  const auto it=std::ranges::find(doc().ropes_,owner,&RopeIntent::owner);return it==doc().ropes_.end()?nullptr:&*it;
}
bool PhysicsFamily::set_rope(RopeIntent value) {
  if(!valid_rope(value)||!compatible_rope_owner(doc(),value)||rigid_body(value.owner)||fluid(value.owner))return false;
  const auto* board=doc().owning_artboard(value.owner);if(!board)return false;
  for(const auto& a:value.attachments)if(a.target.owner) {
    if(*a.target.owner==value.owner)return false;
    const auto* target=doc().owning_artboard(*a.target.owner);
    if(target&&target!=board)return false;
  }
  // Membership can change outside this command. Evaluation also checks conflicts
  // and disables conflicting assignments without altering the authored references.
  const auto* path=doc().find_path(value.owner);std::vector<Uuid> supported;
  for(const auto& id:value.pin_tags) {
    const auto tag=std::ranges::find(path->point_selection_tags,id,&PointSelectionTag::id);
    if(tag!=path->point_selection_tags.end())for(const auto& member:tag->members)
      if(std::ranges::find(supported,member)==supported.end())supported.push_back(member);
  }
  for(const auto& a:value.attachments) {
    const auto tag=std::ranges::find(path->point_selection_tags,a.source_tag,&PointSelectionTag::id);
    if(tag==path->point_selection_tags.end())continue;
    for(const auto& member:a.members)if(tag->contains(member.anchor)) {
      if(std::ranges::find(supported,member.anchor)!=supported.end())return false;
      supported.push_back(member.anchor);
    }
  }
  if (value.settings_link) for (const auto& peer : doc().ropes_)
    if (peer.owner != value.owner && peer.settings_link == value.settings_link &&
        (doc().effective_lock(peer.owner, LockScope::full_branch) ||
         doc().effective_lock(peer.owner, LockScope::transform))) return false;
  auto it=std::ranges::find(doc().ropes_,value.owner,&RopeIntent::owner);
  if(it!=doc().ropes_.end()){value.id=it->id;if(value==*it)return true;*it=value;}
  else {value.id=make_uuid_v7();doc().ropes_.push_back(value);}
  if(!physics_world(board->id)) {
    PhysicsWorldIntent world;world.artboard=board->id;world.origin={board->width*.5,board->height*.5};
    world.start_frame=doc().timeline(board->id).playback_start;(void)set_physics_world(world);
  }
  std::vector<Uuid> changed{value.owner};
  if (value.settings_link) for (auto& peer : doc().ropes_) {
    if (peer.owner == value.owner || peer.settings_link != value.settings_link) continue;
    auto updated = peer;
    for (const auto& field : kRopeNumbers) updated.*field.member = value.*field.member;
    updated.enabled = value.enabled; updated.self_collision = value.self_collision;
    if (updated == peer) continue;
    peer = std::move(updated); changed.push_back(peer.owner);
  }
  doc().mark_changed(std::move(changed),false);return true;
}
bool PhysicsFamily::remove_rope(const Uuid& owner) {
  if(!doc().ropes_.erase_if([&](const auto& r){return r.owner==owner;}))return false;
  doc().mark_changed({owner},false);return true;
}
}
