#include "vecto/core/editor_core.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/physics_evaluation.hpp"
#include "vecto/core/generated_selection_outputs.hpp"
#include "vecto/core/rope.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
namespace vecto::core {
ActionResult PhysicsCommands::add_ropes() {
  auto candidate=editor_.session_.document;std::size_t count{};std::string error;
  for(const auto& id:editor_.session_.selection.ordered) {
    if(editor_.session_.document.effective_lock(id,LockScope::full_branch)||editor_.session_.document.effective_lock(id,LockScope::transform))continue;
    RopeIntent rope;rope.owner=id;const auto reason=rope_eligibility(candidate,rope);
    if(!reason.empty()){error=reason;continue;}
    if(!candidate.physics.rope(id)) {
      if(!candidate.physics.set_rope(rope))return {false,"Cannot add Rope"};
      PhysicsDefinition preview;preview.world=*candidate.physics.physics_world(candidate.owning_artboard(id)->id);
      std::string diagnostic;append_rope_physics(candidate,preview,diagnostic);
      if(std::ranges::none_of(preview.ropes,[&](const auto& r){return r.owner==id;}))return {false,diagnostic};
    }
    ++count;
  }
  if(!count)return {false,error.empty()?"Select an unlocked open Curve or Point Loom":error};
  if(candidate==editor_.session_.document)return {true,"Selected objects already have Rope"};
  return editor_.structural_action("Add Rope",[&]{editor_.session_.document=std::move(candidate);return true;});
}
ActionResult PhysicsCommands::remove_ropes(std::optional<Uuid> owner) {
  return editor_.structural_action("Remove Rope",[&]{bool changed=false;
    const auto owners=owner?std::vector<Uuid>{*owner}:editor_.session_.selection.ordered;
    for(const auto& id:owners)if(!editor_.session_.document.effective_lock(id,LockScope::full_branch)&&!editor_.session_.document.effective_lock(id,LockScope::transform))
      changed=editor_.session_.document.physics.remove_rope(id)||changed;
    return changed;});
}
ActionResult PhysicsCommands::edit_ropes(const std::function<void(RopeIntent&)>& edit) {
  auto candidate=editor_.session_.document;std::size_t count{};
  for(const auto& id:editor_.session_.selection.ordered)if(const auto* old=editor_.session_.document.physics.rope(id)) {
    if(editor_.session_.document.effective_lock(id,LockScope::full_branch)||editor_.session_.document.effective_lock(id,LockScope::transform))continue;
    auto r=*old;edit(r);
    if(r.owner!=id||r.id!=old->id||!candidate.physics.set_rope(r))return {false,"Invalid rope settings; nothing changed"};
    ++count;
  }
  if(!count)return {false,"Select an unlocked Rope"};
  if(candidate==editor_.session_.document)return {true,{}};
  const auto before=editor_.snapshot();editor_.timeline_.playing=false;editor_.session_.document=std::move(candidate);editor_.evaluate();
  if(!editor_.session_.transaction)editor_.push_history("Edit Ropes",before);
  return {true,{}};
}
ActionResult PhysicsCommands::create_rope_endpoint_pins() {
  auto candidate=editor_.session_.document;std::size_t count{};
  for(const auto& id:editor_.session_.selection.ordered)if(const auto* original=editor_.session_.document.physics.rope(id)) {
    if(editor_.session_.document.effective_lock(id,LockScope::full_branch)||editor_.session_.document.effective_lock(id,LockScope::transform))continue;
    const auto* path=candidate.find_path(id);
    if(const auto* loom=candidate.find_generate_modifier(id);loom&&loom->kind==GenerateModifierKind::point_loom) {
      if(!generated_selection_enabled(*loom,"generated/first_and_last"))
        return {false,"Enable First and Last in Point Loom's Output tab, then assign endpoint pins"};
      auto r=*original;
      if(std::ranges::find(r.pin_outputs,"generated/first_and_last")==r.pin_outputs.end())r.pin_outputs.push_back("generated/first_and_last");
      if(!candidate.physics.set_rope(r))return {false,"Cannot assign Point Loom endpoint pins"};
      ++count;continue;
    }
    if(!path||path->contours.size()!=1||path->contours[0].anchors.size()<2)return {false,"Endpoint pins need one open Curve"};
    auto tags=path->point_selection_tags;PointSelectionTag tag;tag.id=make_uuid_v7();tag.name="Rope endpoints";
    tag.members={path->contours[0].anchors.front().id,path->contours[0].anchors.back().id};
    std::ranges::sort(tag.members,{},&Uuid::text);tags.push_back(tag);
    auto r=*original;r.pin_tags.push_back(tag.id);
    if(!candidate.replace_point_selection_tags(id,std::move(tags))||!candidate.physics.set_rope(r))return {false,"Cannot create endpoint pins"};
    ++count;
  }
  if(!count)return {false,"Select an unlocked Rope"};
  return editor_.structural_action("Create Rope Endpoint Pins",[&]{editor_.session_.document=std::move(candidate);return true;});
}
ActionResult PhysicsCommands::attach_rope(const Uuid& source_tag,AttachmentReference target,
    RopeAttachmentSide side,bool each_member) {
  if(editor_.session_.selection.ordered.size()!=1)return {false,"Select one Rope to assign its point set"};
  const auto owner=editor_.session_.selection.ordered[0];const auto* r=editor_.session_.document.physics.rope(owner);
  const auto* board=editor_.session_.document.owning_artboard(owner);
  if(!r||!board||!target.owner)return {false,"Choose a Rope and a Rigid Body target"};
  if(side!=RopeAttachmentSide::both&&side!=RopeAttachmentSide::before&&side!=RopeAttachmentSide::after)
    return {false,"Invalid support side"};
  const auto* world=editor_.session_.document.physics.physics_world(board->id);
  const auto source=sampled_document_at_frame(editor_.session_.document.physics.physics_source_document(),world?world->start_frame:0,0,{});
  std::string diagnostic;const auto location=resolve_attachment(source,board->id,target,diagnostic);
  if(!location)return {false,diagnostic};
  const auto* path=source->find_path(owner);if(!path||path->contours.size()!=1)return {false,"Rope needs one rest contour"};
  const auto tag=std::ranges::find(path->point_selection_tags,source_tag,&PointSelectionTag::id);
  if(tag==path->point_selection_tags.end()||tag->members.empty()||(!each_member&&tag->members.size()!=1))
    return {false,"Choose one source point, or explicitly use Each member"};
  const auto target_world=source->world_matrix(*target.owner),rope_world=source->world_matrix(owner);
  const auto board_world=affine_from(source->find_artboard(board->id)->transform);
  if(!target_world||!rope_world||!inverse(*target_world))return {false,"Singular attachment transform"};
  const auto to_target=compose(*inverse(*target_world),*rope_world);
  const auto local_base=transform_point(compose(*inverse(*target_world),board_world),*location);
  RopeAttachment assignment;assignment.id=make_uuid_v7();assignment.source_tag=source_tag;
  assignment.target=target;assignment.each_member=each_member;
  const auto& contour=path->contours[0];
  for(std::size_t i=0;i<contour.anchors.size();++i)if(tag->contains(contour.anchors[i].id)) {
    RopeAttachmentMember member;member.anchor=contour.anchors[i].id;
    if(side==RopeAttachmentSide::before) {
      if(!i)return {false,"The first anchor has no Before segment"};
      member.segment=contour.segments[i-1];
    } else if(side==RopeAttachmentSide::after) {
      if(i>=contour.segments.size())return {false,"The last anchor has no After segment"};
      member.segment=contour.segments[i];
    }
    if(each_member){const auto p=transform_point(to_target,contour.anchors[i].position);member.target_offset={p.x-local_base.x,p.y-local_base.y};}
    assignment.members.push_back(member);
  }
  return edit_ropes([&](auto& value){value.attachments.push_back(assignment);});
}
}

