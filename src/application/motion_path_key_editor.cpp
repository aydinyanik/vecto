#include "vecto/core/editor_core.hpp"
#include "vecto/core/motion_commands.hpp"
#include "vecto/core/motion_path.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
constexpr std::array<std::string_view,2> position_properties{kTransformPositionX,kTransformPositionY};
const AnimationKey* key_at(const Document& doc, const Uuid& owner, std::string_view property, double frame) {
  const auto* track = doc.find_container_animation_track(owner,property);
  if (!track) return nullptr;
  const auto key = std::ranges::find(track->keys,frame,&AnimationKey::frame);
  return key == track->keys.end() ? nullptr : &*key;
}
std::optional<double> position_value(const Document& doc, const Uuid& owner, std::string_view property, double frame) {
  auto value = animation_base_value(doc,owner,property);
  if (const auto* track = doc.find_container_animation_track(owner,property); track && track->enabled)
    if (auto sampled = sample_track(*track,frame)) value = sampled;
  if (!value || !std::holds_alternative<double>(*value)) return {};
  return std::get<double>(*value);
}
// Sample the same transform/prefix/parent chain as the displayed path. Position
// channels are affine in world space, even with animated rotated/scaled parents.
std::optional<AffineTransform> position_space(const Document& doc, const Uuid& owner, double frame) {
  auto input = MotionPathCache::input(doc,owner);
  if (input.unavailable || input.chain.empty()) return {};
  auto& local = input.chain.back();
  std::erase_if(local.tracks,[](const auto& track) {
    return track.property == kTransformPositionX || track.property == kTransformPositionY;
  });
  local.transform.affine.reset(); local.transform.position = {};
  const auto zero = MotionPathCache::pivot(input,frame);
  local.transform.position.x = 1;
  const auto x = MotionPathCache::pivot(input,frame);
  local.transform.position = {0,1};
  const auto y = MotionPathCache::pivot(input,frame);
  if (!zero || !x || !y) return {};
  return inverse(AffineTransform{x->x-zero->x,x->y-zero->y,y->x-zero->x,y->y-zero->y,zero->x,zero->y});
}
struct PositionTarget { Uuid owner; double frame{}; Point world; std::size_t depth{}; };
} // namespace

ActionResult MotionCommands::stream_position_key_offset(Point offset) {
  if (!editor_.session_.transaction || !editor_.session_.transaction->key_selection)
    return {false,"Moving position keys requires a key gesture"};
  if (!std::isfinite(offset.x) || !std::isfinite(offset.y)) return {false,"Position must be finite"};
  const auto& baseline = editor_.session_.transaction->before.document;
  std::vector<PositionTarget> targets;
  for (const auto& ref : editor_.session_.transaction->key_selection->keys) {
    const auto* track = baseline.find_container_animation_track(ref.track);
    if (!track || !track->enabled || (track->property != kTransformPositionX && track->property != kTransformPositionY) ||
        std::ranges::find(editor_.session_.transaction->before.selection.ordered,track->owner) == editor_.session_.transaction->before.selection.ordered.end())
      return {false,"Select editable position keys on the selected objects"};
    const auto key = std::ranges::find(track->keys,ref.key,&AnimationKey::id);
    if (key == track->keys.end()) return {false,"Position key is missing"};
    if (std::ranges::any_of(targets,[&](const auto& t) { return t.owner == track->owner && t.frame == key->frame; })) continue;
    const auto input = MotionPathCache::input(baseline,track->owner);
    const auto world = MotionPathCache::pivot(input,key->frame);
    if (!world || !position_space(baseline,track->owner,key->frame)) return {false,"This position has no reversible world-space mapping"};
    targets.push_back({track->owner,key->frame,*world,input.chain.size()});
  }
  if (targets.empty()) return {false,"Select position keys first"};
  // Ancestor keys move first, so descendants receive only the remaining offset.
  std::ranges::stable_sort(targets,{},&PositionTarget::depth);
  Document seed = editor_.session_.transaction->position_key_seed.value_or(baseline);
  Document candidate = seed;
  std::vector<TrackKeyRef> unused;
  bool expanded;
  do {
    expanded = false; candidate = seed; unused.clear();
    for (const auto& target : targets) {
      if (expanded) break;
      const auto space = position_space(candidate,target.owner,target.frame);
      if (!space) return {false,"This position has no reversible world-space mapping"};
      const auto local = transform_point(*space,{target.world.x+offset.x,target.world.y+offset.y});
      for (std::size_t axis = 0; axis < position_properties.size(); ++axis) {
        const auto property = position_properties[axis];
        const auto base = position_value(baseline,target.owner,property,target.frame);
        double value = axis ? local.y : local.x;
        if (!base || !std::isfinite(value)) return {false,"Position cannot be sampled"};
        const auto* original = key_at(baseline,target.owner,property,target.frame);
        const bool moved = std::abs(value-*base) > 1e-9;
        if (!moved) value = *base;
        if (!original && !moved) {
          if (const auto* key = key_at(candidate,target.owner,property,target.frame))
            unused.push_back({candidate.find_container_animation_track(target.owner,property)->id,key->id});
          continue;
        }
        if (auto refusal = selected_layer_channel_refusal(baseline,target.owner,property); !refusal.empty())
          return {false,std::move(refusal)};
        const auto* track = baseline.find_container_animation_track(target.owner,property);
        if ((track && !track->enabled) || !animation_component_editable(baseline,{target.owner,std::string(property)}))
          return {false,"The position channel is disabled or locked"};
        if (!key_at(seed,target.owner,property,target.frame)) {
          // A new axis keeps the original position at the other authored endpoints.
          if (!track) {
            const auto* companion = baseline.find_container_animation_track(target.owner,position_properties[1-axis]);
            if (companion && !companion->keys.empty()) for (const double frame : {companion->keys.front().frame,companion->keys.back().frame})
              if (frame != target.frame && !seed.upsert_animation_key(target.owner,std::string(property),frame,*base,editor_.timeline_.default_interpolation))
                return {false,"Companion position key could not be created"};
          }
          if (!seed.upsert_animation_key(target.owner,std::string(property),target.frame,*base,editor_.timeline_.default_interpolation))
            return {false,"Cannot insert a companion key inside a procedural interval"};
          // Restart from the enriched, unmoved seed. Existing key/track identities
          // remain stable, and all selected targets still publish atomically.
          expanded = true;
          break;
        }
        const auto* key = key_at(candidate,target.owner,property,target.frame);
        const auto* destination = candidate.find_container_animation_track(target.owner,property);
        if (!key || !candidate.edit_animation_keys({{{destination->id,key->id},target.frame,value,key->tangents}}))
          return {false,"Position key edit rejected without mutation"};
      }
    }
  } while (expanded);
  if (!unused.empty() && !candidate.delete_animation_keys(unused)) return {false,"Companion key cleanup failed"};
  // Do not retain a new axis when the pointer returns to its original position.
  for (const auto& target : targets) for (const auto property : position_properties) {
    if (baseline.find_container_animation_track(target.owner,property)) continue;
    const auto* track = candidate.find_container_animation_track(target.owner,property);
    const auto base = animation_base_value(baseline,target.owner,property);
    if (track && base && std::ranges::all_of(track->keys,[&](const auto& key) { return key.value == *base; })) {
      const auto id = track->id;
      if (!candidate.delete_animation_track(id)) return {false,"Companion track cleanup failed"};
    }
  }
  editor_.session_.transaction->position_key_seed = std::move(seed);
  editor_.session_.document = std::move(candidate);
  editor_.evaluate(); return {true,{}};
}
} // namespace vecto::core
