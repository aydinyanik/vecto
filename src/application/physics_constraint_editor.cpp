#include "vecto/core/editor_core.hpp"
#include "vecto/core/point_tag_commands.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/creation_commands.hpp"
#include "vecto/core/physics_commands.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/physics_evaluation.hpp"
#include "vecto/core/physics_constraint_channels.hpp"
#include "vecto/core/document_algorithms.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
#include "physics_hinge_creation.inc"

ActionResult PhysicsCommands::create_hinge(CreationMode mode) { return create_constraint(ConstraintKind::hinge,mode); }
ActionResult PhysicsCommands::create_constraint(ConstraintKind kind,CreationMode mode) {
  if(constraint_name(kind).empty())return {false,"Unknown constraint kind"};
  return editor_.creation.create_node(NodeKind::physics_constraint,mode,kind);
}
ActionResult PhysicsCommands::set_constraint_rest_lengths() {
  const auto source=editor_.session_.document.physics.physics_source_document();
  return edit_physics_constraints([&](auto& c){
    if(c.settings.kind!=ConstraintKind::distance&&c.settings.kind!=ConstraintKind::spring&&c.settings.kind!=ConstraintKind::tether)return;
    const auto* board=source.owning_artboard(c.id);if(!board)return;
    const auto* world=source.physics.physics_world(board->id);
    if(c.cloner) {
      if(!world)return;
      std::string warning;const auto definition=physics_definition(source,*world,warning);
      const auto joint=std::ranges::find_if(definition.hinges,[&](const auto& joint){return joint.source==c.id&&joint.a&&joint.b;});
      if(joint==definition.hinges.end())return;
      c.settings.rest_length=c.settings.maximum_length=std::hypot(joint->anchor_a.x-joint->anchor_b.x,joint->anchor_a.y-joint->anchor_b.y)/world->units_per_meter;
      return;
    }
    const auto sampled=sampled_document_at_frame(source,world?world->start_frame:0,0,{});
    std::string reason;const auto a=resolve_attachment(sampled,board->id,c.a,reason),b=resolve_attachment(sampled,board->id,c.b,reason);
    const double length=a&&b?std::hypot(a->x-b->x,a->y-b->y)/(world?world->units_per_meter:100):0;
    c.settings.rest_length=length;c.settings.maximum_length=length;
  });
}
ActionResult PhysicsCommands::edit_physics_constraints(const std::function<void(PhysicsConstraintIntent&)>& edit) {
  auto candidate=editor_.session_.document;std::size_t count{};
  for(const auto& id:editor_.session_.selection.ordered) {
    const auto* hinge=candidate.physics.find_physics_constraint(id);
    if(!hinge || candidate.effective_lock(id,LockScope::transform)) continue;
    auto copy=*hinge;edit(copy);
    if(copy.id!=id || !candidate.physics.replace_physics_constraint(copy))
      return {false,"Invalid constraint edit or cross-artboard connection; no constraints changed"};
    ++count;
  }
  if(!count)return {false,"No unlocked constraints selected"};
  if(candidate==editor_.session_.document)return {true,{}};
  const auto before=editor_.snapshot();editor_.timeline_.playing=false;editor_.session_.document=std::move(candidate);editor_.evaluate();
  if(!editor_.session_.transaction)editor_.push_history("Edit Constraints",before);
  return {true,std::to_string(count)+" eligible constraint(s)"};
}
ActionResult PhysicsCommands::edit_constraint_property(std::string_view property,AnimationValue value) {
  auto candidate=editor_.session_.document;std::size_t count{};
  for(const auto& id:editor_.properties.animation_property_targets(property)) {
    const auto* c=candidate.physics.find_physics_constraint(id);if(!c)continue;
    auto copy=*c;copy.version=4;
    if(auto* n=constraint_number(copy,property)) {
      const auto* v=std::get_if<double>(&value);const auto [lo,hi]=constraint_range(property);
      if(!v||!std::isfinite(*v)||*v<lo||*v>hi)return {false,"Constraint value outside supported range"};
      *n=*v;
    } else if(auto* b=constraint_flag(copy,property)) {
      const auto* v=std::get_if<bool>(&value);if(!v)return {false,"Expected a Boolean constraint value"};*b=*v;
    } else if(auto* a=constraint_field(copy,property)) {
      if(property.ends_with(".blend")) {
        const auto* v=std::get_if<std::int64_t>(&value);if(!v||*v<0||*v>std::int64_t(FieldBlendMode::power))return {false,"Invalid Field blend"};a->blend_mode=FieldBlendMode(*v);
      } else {
        const auto* v=std::get_if<double>(&value);if(!v||!std::isfinite(*v)||*v<0||*v>1)return {false,"Invalid Field strength"};a->strength=*v;
      }
    } else return {false,"Unknown constraint property"};
    const auto* track=editor_.session_.document.find_base_animation_track(id,property);
    if(track?track->enabled:editor_.timeline_.auto_key) {
      if(!candidate.upsert_animation_key(id,std::string(property),editor_.timeline_.current_frame,value,editor_.timeline_.default_interpolation))return {false,"Constraint key edit failed atomically"};
    } else if(!candidate.physics.replace_physics_constraint(copy))return {false,"Invalid constraint edit"};
    ++count;
  }
  if(!count)return {false,"No unlocked eligible constraints selected"};
  if(candidate==editor_.session_.document)return {true,{}};
  const auto before=editor_.snapshot();editor_.timeline_.playing=false;editor_.session_.document=std::move(candidate);editor_.evaluate();
  if(!editor_.session_.transaction)editor_.push_history("Edit Constraint",before);
  return {true,{}};
}
ActionResult PhysicsCommands::edit_motor_number(std::string_view property,double value,bool document_units) {
  auto candidate=editor_.session_.document;std::size_t count{};
  for(const auto& owner:editor_.properties.animation_property_targets(property)) {
    const auto* source=candidate.physics.find_physics_constraint(owner);
    if(!source||!supports_motor(source->settings.kind))continue;
    auto copy=*source;auto* number=motor_number(copy.motor,property);if(!number)return {false,"Unknown motor number"};
    double authored_value=value;
    if(document_units&&copy.settings.kind==ConstraintKind::slider&&(property==kMotorProperties[0]||property==kMotorProperties[1]||property==kMotorProperties[5])) {
      const auto* board=candidate.owning_artboard(owner);const auto* world=board?candidate.physics.physics_world(board->id):nullptr;
      authored_value/=world?world->units_per_meter:100;
    }
    const auto [low,high]=motor_range(copy.settings.kind,property);
    if(!std::isfinite(authored_value)||authored_value<low||authored_value>high)return {false,"Motor value outside supported range"};
    copy.version=std::max(copy.version,3u);
    if(editor_.timeline_.auto_key) {
      if(!candidate.physics.replace_physics_constraint(copy)||!candidate.upsert_animation_key(owner,std::string(property),editor_.timeline_.current_frame,authored_value,editor_.timeline_.default_interpolation))
        return {false,"Motor key edit failed atomically"};
    } else {*number=authored_value;if(!candidate.physics.replace_physics_constraint(copy))return {false,"Invalid motor edit"};}
    ++count;
  }
  if(!count)return {false,"No unlocked eligible motors selected"};
  if(candidate==editor_.session_.document)return {true,{}};
  const auto before=editor_.snapshot();editor_.timeline_.playing=false;editor_.session_.document=std::move(candidate);editor_.evaluate();
  if(!editor_.session_.transaction)editor_.push_history("Edit Motor",before);
  return {true,{}};
}
ActionResult PhysicsCommands::align_hinge_pivots() {
  auto candidate=editor_.session_.document;std::size_t count{};
  for(const auto& id:editor_.session_.selection.ordered) {
    const auto* c=candidate.physics.find_physics_constraint(id);
    if(!c || candidate.effective_lock(id,LockScope::transform))continue;
    const auto* board=candidate.owning_artboard(id);
    if(!board)return {false,"Missing hinge artboard"};
    const auto* world=candidate.physics.physics_world(board->id);
    auto source=sampled_document_at_frame(candidate,world?world->start_frame:0,0,{});
    std::string reason;const auto a=resolve_attachment(source,board->id,c->a,reason);
    const auto b=resolve_attachment(source,board->id,c->b,reason);
    if(!a || !b)return {false,reason};
    auto copy=*c;
    if(!copy.b.owner) copy.b.offset=*a;
    else {
      const auto matrix=compose(*inverse(affine_from(board->transform)),*source->world_matrix(*copy.b.owner));
      const auto inv=inverse(matrix);if(!inv)return {false,"Endpoint B transform is singular"};
      const auto local_a=transform_point(*inv,*a),local_b=transform_point(*inv,*b);
      copy.b.offset.x+=local_a.x-local_b.x;copy.b.offset.y+=local_a.y-local_b.y;
    }
    if(!candidate.physics.replace_physics_constraint(copy))return {false,"Cannot align hinge pivots"};
    ++count;
  }
  if(!count)return {false,"No unlocked constraints selected"};
  return editor_.structural_action("Use A as Common Hinge Pivot",[&]{editor_.session_.document=std::move(candidate);return true;});
}
} // namespace vecto::core
