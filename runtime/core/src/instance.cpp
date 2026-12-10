// Forward-kinematic pose and region quads (runtime/spec/format.md, section "Pose").

#include "vecto_runtime/instance.hpp"

#include "vecto_runtime/sampling.hpp"

#include "skinning.hpp"  // GAME-010
#include "sequence_attachment.hpp"  // GAME-033

#include <algorithm>
#include <cmath>

namespace vecto_runtime {

namespace {

constexpr double kPi = 3.14159265358979323846;

// Cosine and sine of an angle in degrees, exact at quarter turns.
void turn(double degrees, double& cosine, double& sine) noexcept {
  double reduced = std::fmod(degrees, 360.0);
  if (reduced < 0.0) {
    reduced += 360.0;
  }
  if (reduced == 0.0) {
    cosine = 1.0;
    sine = 0.0;
  } else if (reduced == 90.0) {
    cosine = 0.0;
    sine = 1.0;
  } else if (reduced == 180.0) {
    cosine = -1.0;
    sine = 0.0;
  } else if (reduced == 270.0) {
    cosine = 0.0;
    sine = -1.0;
  } else {
    const double radians = reduced * (kPi / 180.0);
    cosine = std::cos(radians);
    sine = std::sin(radians);
  }
}

// Transverse factor of a bone's carried artwork: stretch^-preserve_area, bounded to
// [1 / (1 + max_width_change), 1 + max_width_change]; 1 for a non-positive stretch.
double width_response(double stretch, double preserve_area, double max_width_change) noexcept {
  if (!(stretch > 0.0)) {
    return 1.0;
  }
  const double limit = 1.0 + max_width_change;
  return std::clamp(std::pow(stretch, -preserve_area), 1.0 / limit, limit);
}

Affine to_affine(double a, double b, double c, double d, double tx, double ty) noexcept {
  return Affine{static_cast<float>(a), static_cast<float>(b), static_cast<float>(c),
                static_cast<float>(d), static_cast<float>(tx), static_cast<float>(ty)};
}

}  // namespace

Instance::Instance(const Character& character) : character_(&character) {
  nodes_.resize(character.node_count());
  slots_.resize(character.slot_count());
  joint_.resize(character.node_count());
  carried_.resize(character.node_count());
  constraint_state_.prepare(character);  // GAME-020
  secondary_motion_.prepare(character);  // GAME-021
  control_state_.prepare(character);     // GAME-022
  // GAME-030: the mixer and its posing scratch, sized once for this character.
  mixer_ = Mixer(character);
  // GAME-010: output room for region quads and every mesh at once (skinning.cpp).
  mesh_output_reserve(character, mesh_vertex_reserve_, mesh_index_reserve_);
  init_live_mesh();  // GAME-011: solver scratch, sized once (live_mesh.cpp)
  init_corrections();  // GAME-013: offset scratch, sized once (corrections.cpp)
  mesh_order_.reset(character);  // GAME-012: In Front order state, sized once
  init_curve_follow();  // GAME-014: spine scratch, sized once (curve_follow.cpp)
  draw_order_.reset(character);  // GAME-035: Draw Order state, sized once
  init_sleep();  // GAME-061: the sleep key, sized once (pose_sleep.cpp)
  bone_overrides_.assign(character.node_count(), BoneOverride{});  // GAME-052: sized once
  init_skins();  // GAME-032: the setup skin, overrides sized once (skins.cpp)
}

bool Instance::set_action(std::string_view name) noexcept {
  const std::uint32_t index = character_->find_action(name);
  if (index == kNone) {
    return false;
  }
  set_action_index(index);
  return true;
}

void Instance::set_action_index(std::uint32_t index) noexcept {
  action_ = index < character_->action_count() ? index : kNone;
  position_ = 0;
}

void Instance::set_time(double seconds) noexcept {
  position_ = action_ == kNone ? 0.0 : seconds * static_cast<double>(character_->action(action_).frame_rate);
}

void Instance::advance(double seconds) noexcept {
  const double from = position_;  // GAME-031
  if (action_ != kNone) {
    position_ += seconds * static_cast<double>(character_->action(action_).frame_rate);
  }
  // GAME-031: the single action's events (spec section 13), unless the mixer shows the pose.
  if (action_ != kNone && !mixer_.active()) {
    fire_events(*character_, action_, from, position_, character_->action(action_).loop != 0, kNone, 1.0,
                mixer_.event_threshold(), mixer_.events());
  }
}

void Instance::reset_to_setup() noexcept {
  for (std::uint32_t index = 0; index < nodes_.size(); ++index) {
    const NodeRecord record = character_->node(index);
    NodeState& node = nodes_[index];
    node.parent = record.parent;
    node.bone = record.kind == static_cast<std::uint32_t>(NodeKind::bone);
    node.preserve_area = record.preserve_area;
    node.max_width_change = record.max_width_change;
    node.translate_x = record.translate_x;
    node.translate_y = record.translate_y;
    node.rotate = record.rotate;
    node.scale_x = record.scale_x;
    node.scale_y = record.scale_y;
    node.stretch = record.stretch;
  }
  for (std::uint32_t index = 0; index < slots_.size(); ++index) {
    const SlotRecord record = character_->slot(index);
    SlotState& slot = slots_[index];
    slot.attachment = record.attachment;
    slot.color[0] = record.color_r;
    slot.color[1] = record.color_g;
    slot.color[2] = record.color_b;
    slot.color[3] = record.color_a;
    slot.visible = true;
    slot.sequence_frame = kSequenceSetup;  // GAME-033: the shown sequence's setup frame
  }
  constraint_state_.reset(*character_);  // GAME-020
  control_state_.reset(*character_);     // GAME-022
  skin_track_ = -2.0;  // GAME-032: no Active Skin track has set a value
  mesh_order_.begin_pose();  // GAME-012: every bone has its rest In Front
  draw_order_.begin_pose();  // GAME-035: every entry has its rest Draw Order
}

void Instance::apply_action() noexcept {
  if (action_ == kNone) {
    return;
  }
  const ActionRecord action = character_->action(action_);
  const double local_frame = action_frame(action, position_);
  const std::uint32_t end = action.first_track + action.track_count;
  for (std::uint32_t index = action.first_track; index < end; ++index) {
    const TrackRecord track = character_->track(index);
    const double value = sample_track(*character_, track, local_frame);
    if (track.target_kind == static_cast<std::uint32_t>(TargetKind::node)) {
      NodeState& node = nodes_[track.target];
      switch (static_cast<Channel>(track.channel)) {
        case Channel::translate_x:
          node.translate_x = value;
          break;
        case Channel::translate_y:
          node.translate_y = value;
          break;
        case Channel::rotate:
          node.rotate = value;
          break;
        case Channel::scale_x:
          node.scale_x = value;
          break;
        case Channel::scale_y:
          node.scale_y = value;
          break;
        case Channel::stretch:
          node.stretch = value;
          break;
        case Channel::in_front:  // GAME-012: orders a Live Mesh attachment's triangles
          mesh_order_.set_in_front(track.target, value);
          break;
        case Channel::draw_order:  // GAME-035: moves the node's slots in the draw order
          draw_order_.set(draw_order_.entry(TargetKind::node, track.target), value);
          break;
        default:
          // in_front orders triangles inside mesh attachments; cutouts ignore it.
          break;
      }
      continue;
    }
    // GAME-022: a control's value, a pose's weight, a Path Follow entry's progress.
    if (track.target_kind == kControlTargetKind) {
      control_state_.value[std::size_t(track.target) * 2 + (track.channel == kControlChannelValueY ? 1 : 0)] = value;
      continue;
    }
    if (track.target_kind == kPoseTargetKind) {
      control_state_.weight[track.target] = value;
      continue;
    }
    if (track.target_kind == kConstraintTargetKind && track.channel == kConstraintChannelProgress) {
      const ConstraintRecord entry = character_->constraint(track.target);
      for (std::uint32_t target = 0; target < entry.target_count; ++target) {
        control_state_.progress[entry.first_target + target] = value;
      }
      continue;
    }
    // GAME-032: the Active Skin track.
    if (track.target_kind == kSkinTargetKind) {
      skin_track_ = value;
      continue;
    }
    // GAME-020: a constraint's strength track.
    if (track.target_kind == kConstraintTargetKind) {
      constraint_state_.strength[track.target] = value;
      continue;
    }
    SlotState& slot = slots_[track.target];
    switch (static_cast<Channel>(track.channel)) {
      case Channel::attachment:
        slot.attachment = value < 0.0 ? kNone : static_cast<std::uint32_t>(value);
        break;
      case Channel::color_r:
        slot.color[0] = value;
        break;
      case Channel::color_g:
        slot.color[1] = value;
        break;
      case Channel::color_b:
        slot.color[2] = value;
        break;
      case Channel::color_a:
        slot.color[3] = value;
        break;
      case Channel::visible:
        slot.visible = value >= 0.5;
        break;
      case Channel::sequence_frame:
        slot.sequence_frame = value;  // GAME-033
        break;
      case Channel::draw_order:  // GAME-035: moves the slot in the draw order
        draw_order_.set(draw_order_.entry(TargetKind::slot, track.target), value);
        break;
      default:
        break;
    }
  }
}

void Instance::solve_world(Pose& out) noexcept {
  out.world_.resize(nodes_.size());
  for (std::uint32_t index = 0; index < nodes_.size(); ++index) {
    const NodeState& node = nodes_[index];
    double translate_x = node.translate_x;
    double translate_y = node.translate_y;
    Matrix parent{1, 0, 0, 1, 0, 0};
    if (node.parent != kNone) {
      const NodeState& owner = nodes_[node.parent];
      if (owner.bone && node.bone) {
        // A child bone keeps its own frame; only its joint moves with the stretch.
        translate_x *= owner.stretch;
        translate_y *= width_response(owner.stretch, owner.preserve_area, owner.max_width_change);
        parent = joint_[node.parent];
      } else {
        parent = carried_[node.parent];
      }
    }
    double cosine = 1;
    double sine = 0;
    turn(node.rotate, cosine, sine);
    const double la = cosine * node.scale_x;
    const double lb = sine * node.scale_x;
    const double lc = -sine * node.scale_y;
    const double ld = cosine * node.scale_y;
    Matrix& world = joint_[index];
    world.a = parent.a * la + parent.c * lb;
    world.b = parent.b * la + parent.d * lb;
    world.c = parent.a * lc + parent.c * ld;
    world.d = parent.b * lc + parent.d * ld;
    world.tx = parent.a * translate_x + parent.c * translate_y + parent.tx;
    world.ty = parent.b * translate_x + parent.d * translate_y + parent.ty;
    Matrix& carried = carried_[index];
    carried = world;
    if (node.bone) {
      const double across = width_response(node.stretch, node.preserve_area, node.max_width_change);
      carried.a = world.a * node.stretch;
      carried.b = world.b * node.stretch;
      carried.c = world.c * across;
      carried.d = world.d * across;
    }
    out.world_[index] = to_affine(world.a, world.b, world.c, world.d, world.tx, world.ty);
  }
}

void Instance::emit_regions(Pose& out) noexcept {
  out.vertices_.clear();
  out.indices_.clear();
  out.draws_.clear();
  out.vertices_.reserve(slots_.size() * 4);
  out.indices_.reserve(slots_.size() * 6);
  out.draws_.reserve(slots_.size());
  for (const std::uint32_t index : draw_order_.order()) {  // GAME-035: the slots in Draw Order
    const SlotState& slot = slots_[index];
    if (!slot.visible || slot.attachment == kNone) {
      continue;
    }
    const AttachmentRecord attachment = character_->attachment(slot.attachment);
    if (attachment.kind == static_cast<std::uint32_t>(AttachmentKind::mesh)) {
      emit_mesh(out, index, attachment);  // GAME-010: skinning after world transforms
      continue;
    }
    // GAME-033: a sequence attachment draws its shown frame's region like a region
    // attachment (sequence_attachment.cpp); a frame without a region draws nothing.
    const bool sequence = attachment.kind == static_cast<std::uint32_t>(AttachmentKind::sequence);
    RegionAttachmentRecord sequence_placed{};
    if (sequence && !sequence_frame_placement(*character_, attachment, shown_sequence_frame(slot, attachment),
                                              sequence_placed)) {
      continue;
    }
    if (!sequence && attachment.kind != static_cast<std::uint32_t>(AttachmentKind::region)) {
      continue;
    }
    const RegionAttachmentRecord placed =
        sequence ? sequence_placed : character_->region_attachment(attachment.data);
    const RegionRecord region = character_->region(placed.region);
    const PageRecord page = character_->page(region.page);
    const SlotRecord slot_record = character_->slot(index);

    // Attachment frame = carried frame of the slot's node * translate * rotate * scale.
    const Matrix& owner = carried_[slot_record.node];
    double cosine = 1;
    double sine = 0;
    turn(placed.rotate, cosine, sine);
    const double la = cosine * placed.scale_x;
    const double lb = sine * placed.scale_x;
    const double lc = -sine * placed.scale_y;
    const double ld = cosine * placed.scale_y;
    const Matrix placement{owner.a * la + owner.c * lb,
                       owner.b * la + owner.d * lb,
                       owner.a * lc + owner.c * ld,
                       owner.b * lc + owner.d * ld,
                       owner.a * placed.x + owner.c * placed.y + owner.tx,
                       owner.b * placed.x + owner.d * placed.y + owner.ty};

    const double scale = page.scale;
    const double width = region.width;
    const double height = region.height;
    const double left = (static_cast<double>(region.offset_x) - static_cast<double>(region.pivot_x)) / scale;
    const double top = (static_cast<double>(region.offset_y) - static_cast<double>(region.pivot_y)) / scale;
    const double right = left + width / scale;
    const double bottom = top + height / scale;
    const double page_width = page.width;
    const double page_height = page.height;

    // Corners TL, BL, BR, TR: counter-clockwise in the Y-up sense.
    const double corner_x[4] = {left, left, right, right};
    const double corner_y[4] = {top, bottom, bottom, top};
    const double image_x[4] = {0, 0, width, width};
    const double image_y[4] = {0, height, height, 0};
    const auto first_vertex = static_cast<std::uint32_t>(out.vertices_.size());
    for (int corner = 0; corner < 4; ++corner) {
      double page_x = region.x + image_x[corner];
      double page_y = region.y + image_y[corner];
      if (region.rotated != 0) {
        // Stored a quarter turn clockwise: image (x, y) sits at page (x0 + h - y, y0 + x).
        page_x = region.x + height - image_y[corner];
        page_y = region.y + image_x[corner];
      }
      const double x = corner_x[corner];
      const double y = corner_y[corner];
      out.vertices_.push_back(Vertex{
          static_cast<float>(placement.a * x + placement.c * y + placement.tx),
          static_cast<float>(placement.b * x + placement.d * y + placement.ty),
          static_cast<float>(page_x / page_width),
          static_cast<float>(page_y / page_height),
          static_cast<float>(slot.color[0] * placed.color_r),
          static_cast<float>(slot.color[1] * placed.color_g),
          static_cast<float>(slot.color[2] * placed.color_b),
          static_cast<float>(slot.color[3] * placed.color_a),
      });
    }
    const auto first_index = static_cast<std::uint32_t>(out.indices_.size());
    const std::uint32_t pattern[6] = {0, 1, 2, 0, 2, 3};
    for (const std::uint32_t offset : pattern) {
      out.indices_.push_back(first_vertex + offset);
    }
    out.draws_.push_back(DrawItem{index, slot.attachment, region.page,
                                  static_cast<BlendMode>(slot_record.blend), first_index, 6});
  }
}

void Instance::pose(Pose& out) {
  ++work_.poses;  // GAME-061
  reset_to_setup();
  // GAME-030: mixer sampling comes first in the pose order; while the mixer is active it
  // replaces the single action.
  if (mixer_.active()) {
    mixer_.apply(*this);
  } else {
    apply_action();
  }
  apply_skins();  // GAME-032: skins, attachments and tints game code set, over the sampled slots
  run_controls(*this);  // GAME-022: controls and pose sets, before forward kinematics
  apply_bone_overrides();  // GAME-052: game code's overrides, after the pose sets, the last stage before forward kinematics
  solve_world(out);
  run_constraints(*this, out);  // GAME-020: after forward kinematics, before the quads
  secondary_motion_.finish_pose();  // GAME-021: the time it stepped is used up
  draw_order_.resolve();  // GAME-035: the slot order, part of the sleep key below
  // GAME-061: the output `out` holds is current when nothing after the world transforms
  // would change (pose_sleep.cpp); then nothing below runs.
  if (output_current(out)) {
    return;
  }
  begin_live_mesh_pose();       // GAME-011: mesh solve after the final world transforms, on demand
  emit_regions(out);
  output_written(out);  // GAME-061
}

}  // namespace vecto_runtime
