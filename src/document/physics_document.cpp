#include "vecto/core/animation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/physics.hpp"
#include "vecto/core/rope.hpp"
#include "vecto/core/document_intents.hpp"
#include <algorithm>
#include <cmath>
#include <iterator>

namespace vecto::core {
bool valid_physics(const RigidBodyIntent& body) noexcept {
  if (body.settings_link && !is_uuid_v7(body.settings_link->text())) return false;
  if (body.mode != RigidBodyMode::dynamic && body.mode != RigidBodyMode::static_body &&
      body.mode != RigidBodyMode::kinematic)
    return false;
  if (body.collision_shape != CollisionShapeMode::filled_region &&
      body.collision_shape != CollisionShapeMode::convex_hull &&
      body.collision_shape != CollisionShapeMode::soft_body) return false;
  if (body.collision_shape == CollisionShapeMode::soft_body && body.mode != RigidBodyMode::dynamic) return false;
  if(std::floor(body.collision_category)!=body.collision_category||std::floor(body.collision_mask)!=body.collision_mask)return false;
  if(!valid_fracture(body.fracture))return false;
  return std::ranges::all_of(kPhysicsNumbers, [&](const auto& field) {
    const double value = body.*field.member;
    return std::isfinite(value) && value >= field.minimum && value <= field.maximum;
  });
}
bool valid_physics(const PhysicsWorldIntent& world) noexcept {
  return std::isfinite(world.gravity_x) && std::abs(world.gravity_x) <= 100 &&
      std::isfinite(world.gravity_y) && std::abs(world.gravity_y) <= 100 &&
      std::isfinite(world.units_per_meter) && world.units_per_meter >= 1 &&
      world.units_per_meter <= 100000 && std::isfinite(world.origin.x) &&
      std::isfinite(world.origin.y) && world.start_frame >= -1000000000 &&
      world.start_frame <= 1000000000 &&
      (world.tick_rate == 60 || world.tick_rate == 120) &&
      (world.substeps == 1 || world.substeps == 2 || world.substeps == 4 || world.substeps == 8);
}
const std::vector<RigidBodyIntent>& PhysicsFamily::rigid_bodies() const noexcept { return doc().rigid_bodies_; }
const std::vector<PhysicsWorldIntent>& PhysicsFamily::physics_worlds() const noexcept { return doc().physics_worlds_; }
const RigidBodyIntent* PhysicsFamily::rigid_body(const Uuid& owner) const noexcept {
  const auto found = std::ranges::find(doc().rigid_bodies_, owner, &RigidBodyIntent::owner);
  return found == doc().rigid_bodies_.end() ? nullptr : &*found;
}
const PhysicsWorldIntent* PhysicsFamily::physics_world(const Uuid& board) const noexcept {
  const auto found = std::ranges::find(doc().physics_worlds_, board, &PhysicsWorldIntent::artboard);
  return found == doc().physics_worlds_.end() ? nullptr : &*found;
}
bool PhysicsFamily::set_rigid_body(RigidBodyIntent body) {
  if (!valid_physics(body) || !doc().object_of(body.owner) || rope(body.owner) || fluid(body.owner)) return false;
  if (body.settings_link) for (const auto& peer : doc().rigid_bodies_)
    if (peer.owner != body.owner && peer.settings_link == body.settings_link &&
        (doc().effective_lock(peer.owner, LockScope::full_branch) ||
         doc().effective_lock(peer.owner, LockScope::transform) || physics_bake(peer.owner))) return false;
  if (body.enabled && physics_bake(body.owner) && !unbake_physics({body.owner})) return false;
  const auto* board = doc().owning_artboard(body.owner);
  if (!board) return false;
  auto found = std::ranges::find(doc().rigid_bodies_, body.owner, &RigidBodyIntent::owner);
  if (found != doc().rigid_bodies_.end()) {
    body.id = found->id;
    if (*found == body && physics_world(board->id)) return true;
    *found = body;
  } else {
    body.id = make_uuid_v7();
    doc().rigid_bodies_.push_back(body);
  }
  if (!physics_world(board->id)) {
    PhysicsWorldIntent world;
    world.id = make_uuid_v7(); world.artboard = board->id;
    world.origin = {board->width * .5, board->height * .5};
    world.start_frame = doc().timeline(board->id).playback_start;
    doc().physics_worlds_.push_back(world);
  }
  std::vector<Uuid> changed{body.owner};
  if (body.settings_link) for (auto& peer : doc().rigid_bodies_) {
    if (peer.owner == body.owner || peer.settings_link != body.settings_link) continue;
    auto value = body; value.id = peer.id; value.owner = peer.owner;
    if (value == peer) continue;
    peer = std::move(value); changed.push_back(peer.owner);
  }
  doc().mark_changed(std::move(changed), false);
  return true;
}
bool PhysicsFamily::remove_rigid_body(const Uuid& owner) {
  if (physics_bake(owner) && !unbake_physics({owner})) return false;
  if (!doc().rigid_bodies_.erase_if([&](const auto& body) { return body.owner == owner; }))
    return false;
  doc().mark_changed({owner}, false);
  return true;
}
bool PhysicsFamily::set_physics_world(PhysicsWorldIntent world) {
  if (!valid_physics(world) || !doc().find_artboard(world.artboard)) return false;
  auto found = std::ranges::find(doc().physics_worlds_, world.artboard, &PhysicsWorldIntent::artboard);
  if (found == doc().physics_worlds_.end()) {
    world.id = make_uuid_v7(); doc().physics_worlds_.push_back(world);
  } else {
    world.id = found->id;
    if (*found == world) return true;
    *found = world;
  }
  std::vector<Uuid> owners;
  for (const auto& body : doc().rigid_bodies_)
    if (const auto* board = doc().owning_artboard(body.owner); board && board->id == world.artboard)
      owners.push_back(body.owner);
  for(const auto& r:doc().ropes_)if(doc().owning_artboard(r.owner)==doc().find_artboard(world.artboard))owners.push_back(r.owner);
  for(const auto& f:doc().fluids_)if(doc().owning_artboard(f.owner)==doc().find_artboard(world.artboard))owners.push_back(f.owner);
  doc().mark_changed(std::move(owners), false);
  return true;
}
bool PhysicsFamily::duplicate_physics_world(const Uuid& source, const Uuid& target) {
  if (!doc().find_artboard(source) || !doc().find_artboard(target)) return false;
  if (const auto* stored = physics_world(source)) {
    auto copy = *stored;
    copy.artboard = target;
    if (!set_physics_world(std::move(copy))) return false;
  }
  std::vector<AnimationTrack> copies;
  for (const auto& track : doc().base_animation_tracks())
    if (track.owner == source && track.property.starts_with("physics.world.")) {
      auto& copy = copies.emplace_back(track);
      copy.id = make_uuid_v7();
      copy.owner = target;
      for (auto& key : copy.keys) key.id = make_uuid_v7();
    }
  if (copies.empty()) return true;
  auto& tracks = doc().mutable_animation_tracks();
  tracks.insert(tracks.end(), std::make_move_iterator(copies.begin()), std::make_move_iterator(copies.end()));
  doc().mark_changed({}, false);
  return true;
}
} // namespace vecto::core
