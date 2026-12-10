#include "vecto/core/document.hpp"
#include "vecto/core/fluid_intent.hpp"
#include "vecto/core/physics.hpp"
#include "vecto/core/physics_bake_intent.hpp"
#include "vecto/core/physics_force.hpp"
#include "vecto/core/rope.hpp"
#include "vecto/core/document_intents.hpp"
#include <algorithm>
#include <map>
#include <set>
#include <unordered_map>

namespace vecto::core {
const PhysicsBakeIntent* PhysicsFamily::physics_bake(const Uuid& owner) const noexcept {
  const auto at=std::ranges::find(doc().physics_bakes_,owner,&PhysicsBakeIntent::owner);
  return at==doc().physics_bakes_.end()?nullptr:&*at;
}
const std::vector<PhysicsBakeIntent>& PhysicsFamily::physics_bakes() const noexcept { return doc().physics_bakes_; }
bool PhysicsFamily::install_physics_bake(std::vector<AnimationTrack> tracks,
    std::int32_t first,std::int32_t last,std::stop_token stop,std::vector<PhysicsBakeIntent> clone_bakes) {
  if (tracks.empty() || first>last || first < -1000000000 || last>1000000000) return false;
  Document candidate = doc();
  std::map<std::string,PhysicsBakeIntent> populations;
  for(auto& bake:clone_bakes) {
    const auto* cloner=doc().find_generate_modifier(bake.owner);
    if(!cloner||cloner->kind!=GenerateModifierKind::cloner||bake.clones.empty()||populations.contains(bake.owner.text()))return false;
    std::ranges::sort(bake.clones,{},&PhysicsCloneBake::path);
    populations.emplace(bake.owner.text(),std::move(bake));
  }
  std::map<std::string, std::set<std::string>> addresses;
  std::vector<Uuid> owners;
  for (auto& track : tracks) {
    if (stop.stop_requested()) return false;
    const auto* body = rigid_body(track.owner);
    if (!body || (!body->enabled && !physics_bake(track.owner)) || doc().effective_lock(track.owner, LockScope::full_branch) ||
        doc().effective_lock(track.owner, LockScope::transform) || !track.enabled || track.keys.empty() ||
        track.value_type != AnimationValueType::number ||
        (populations.contains(track.owner.text())?!physics_bake_channel(populations.at(track.owner.text()),track.property):
         (track.property != kTransformPositionX && track.property != kTransformPositionY && track.property != kTransformRotation)) ||
        !addresses[track.owner.text()].insert(track.property).second) return false;
    for (const auto& key : track.keys)
      if (key.frame < -1000000000 || key.frame > 1000000000 ||
          (key.interpolation != AnimationInterpolation::step &&
           key.interpolation != AnimationInterpolation::linear &&
           key.interpolation != AnimationInterpolation::spline)) return false;
    auto found = std::ranges::find_if(candidate.mutable_animation_tracks(), [&](const auto& existing) {
      return existing.owner == track.owner && existing.property == track.property;
    });
    if (found == candidate.mutable_animation_tracks().end()) candidate.mutable_animation_tracks().push_back(std::move(track));
    else {
      if (track.id != found->id) return false;
      *found = std::move(track);
    }
  }
  for (const auto& [owner, properties] : addresses) {
    const auto population=populations.find(owner);
    if (properties.size() != 3*(population==populations.end()?1:population->second.clones.size())) return false;
    const Uuid id{owner}; owners.push_back(id);
    auto backup=std::make_shared<PhysicsBakeSource>();
    if (const auto* existing=physics_bake(id)) *backup=*existing->source;
    else if(population==populations.end())for (auto channel:{kTransformPositionX,kTransformPositionY,kTransformRotation})
      if (const auto* original=doc().find_base_animation_track(id,channel)) backup->tracks.push_back(*original);
    candidate.physics_bakes_.erase_if([&](const auto& bake){return bake.owner==id;});
    candidate.physics_bakes_.push_back({id,first,last,false,std::move(backup)});
    if(population!=populations.end())candidate.physics_bakes_.back().clones=std::move(population->second.clones);
    auto tag = std::ranges::find(candidate.rigid_bodies_, id, &RigidBodyIntent::owner);
    tag->enabled = false;
  }
  if (!candidate.finite(stop)) return false;
  candidate.mark_changed(std::move(owners), false);
  for (auto& bake:candidate.physics_bakes_) if (addresses.contains(bake.owner.text())) bake.stale=false;
  doc() = std::move(candidate);
  return true;
}
bool PhysicsFamily::restore_physics_bakes(const std::vector<Uuid>& requested,bool respect_locks) {
  std::vector<Uuid> owners;
  for (const auto& owner:requested) {
    if (!physics_bake(owner) || (respect_locks && (doc().effective_lock(owner,LockScope::full_branch) ||
        doc().effective_lock(owner,LockScope::transform))) || std::ranges::find(owners,owner)!=owners.end()) continue;
    owners.push_back(owner);
  }
  if (owners.empty()) return false;
  std::set<std::string> restored;
  for (const auto& owner:owners) restored.insert(owner.text());
  std::vector<AnimationTrack> tracks;
  for (const auto& track:doc().base_animation_tracks())
    if (!restored.contains(track.owner.text()) ||
        !physics_bake_channel(*physics_bake(track.owner),track.property))
      tracks.push_back(track);
  for (const auto& owner:owners) {
    const auto* backup=physics_bake(owner);
    for (const auto& track:backup->source->tracks) tracks.push_back(track);
    if (auto tag=std::ranges::find(doc().rigid_bodies_,owner,&RigidBodyIntent::owner);tag!=doc().rigid_bodies_.end()) tag->enabled=true;
  }
  doc().physics_bakes_.erase_if([&](const auto& bake){return std::ranges::find(owners,bake.owner)!=owners.end();});
  doc().animation_tracks_=std::make_shared<std::vector<AnimationTrack>>(std::move(tracks));
  doc().animation_track_lookup_.reset(false);
  doc().mark_changed(std::move(owners),false); return true;
}
bool PhysicsFamily::unbake_physics(const std::vector<Uuid>& owners) {
  auto candidate=doc();
  if (!candidate.physics.restore_physics_bakes(owners,true) || !candidate.finite()) return false;
  doc()=std::move(candidate); return true;
}
Document PhysicsFamily::physics_source_document() const {
  auto source=doc(); std::vector<Uuid> owners;
  for (const auto& bake:doc().physics_bakes_) owners.push_back(bake.owner);
  if (!owners.empty()) (void)source.physics.restore_physics_bakes(owners,false);
  return source;
}
void PhysicsFamily::clone_physics_bake(const Uuid& source,const Uuid& target) {
  const auto* bake=physics_bake(source); if (!bake) return;
  auto copy=*bake; copy.owner=target; copy.stale=true;
  std::unordered_map<std::string,Uuid> ids;
  auto remap=[&](const Uuid& id) { auto [it,inserted]=ids.try_emplace(id.text()); if(inserted) it->second=make_uuid_v7(); return it->second; };
  auto clone=[&](AnimationTrack track) {
    track.owner=target; track.id=remap(track.id);
    for (auto& key:track.keys) key.id=remap(key.id);
    return track;
  };
  auto backup=std::make_shared<PhysicsBakeSource>();
  for (const auto& track:bake->source->tracks) backup->tracks.push_back(clone(track));
  copy.source=std::move(backup);
  std::vector<AnimationTrack> active;
  for (const auto& track:doc().base_animation_tracks())
    if(track.owner==source&&physics_bake_channel(*bake,track.property))active.push_back(clone(track));
  auto& tracks=doc().mutable_animation_tracks();
  for (auto& track:active) tracks.push_back(std::move(track));
  doc().physics_bakes_.push_back(std::move(copy));
}

const std::vector<PhysicsForceIntent>& PhysicsFamily::physics_forces() const noexcept {return doc().physics_forces_;}

const std::vector<RopeIntent>& PhysicsFamily::ropes() const noexcept {return doc().ropes_;}

const std::vector<FluidIntent>& PhysicsFamily::fluids() const noexcept { return doc().fluids_; }

} // namespace vecto::core
