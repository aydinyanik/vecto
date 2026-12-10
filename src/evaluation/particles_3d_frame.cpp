#include "vecto/platform/environment.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include "vecto/core/particles_3d_cache.hpp"
#include "particles_3d_fields.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/field_layer_evaluation.hpp"
#include "vecto/core/gradient_color.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/gaussian_splat_source.hpp"
#include "particles_3d_forces.hpp"
#include "particles_3d_birth_motion.hpp"
#include "particles_3d_history.hpp"
#include "particles_3d_image_source.hpp"
#include "particles_3d_look_material.hpp"
#include "particles_3d_object_branch.hpp"
#include "particles_3d_object_shapes.hpp"
#include "particles_3d_object_source.hpp"
#include "particles_3d_shape_source.hpp"
#include "particles_3d_splat_source.hpp"
#include "particles_3d_operators.hpp"
#include "particles_3d_trails.hpp"
#include "vecto/core/frame_document.hpp"
#include <cstdlib>
#include <cstdio>
#include <algorithm>
#include <bit>
#include <atomic>
#include <limits>
#include <cmath>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace vecto::core {
namespace {
constexpr std::size_t kInputMetadataLimit=64U*1024U*1024U;
// VECTO_PARTICLE_DRAW_TRACE is set (MSVC deprecates std::getenv).
bool particle_draw_trace_on() {
#if defined(_WIN32)
  std::size_t size{};
  return getenv_s(&size, nullptr, 0, "VECTO_PARTICLE_DRAW_TRACE") == 0 && size > 0;
#else
  return vecto::platform::environment_set("VECTO_PARTICLE_DRAW_TRACE");
#endif
}
// The start of the tick after `cursor`. 1/rate does not sum exactly in binary, and MSVC's
// long double is a double: a sum within rounding of the tick grid from `origin` snaps onto
// it, so ticks start at the same key-exact times on every platform.
long double next_tick_cursor(long double cursor, long double interval, double origin) {
  const long double next = cursor + interval;
  const long double snapped = origin + std::round((next - origin) / interval) * interval;
  return std::abs(next - snapped) <= interval * 1e-9L ? snapped : next;
}
void admit_metadata(long double required) {
  if(required>kInputMetadataLimit)
    throw std::runtime_error("3D particle simulation input requires at least "+std::to_string(double(required))+
        " bytes; CPU metadata limit is 67108864 bytes (64 MiB). Reduce Pre-roll, Tick Rate, Substeps or timeline history.");
}
template<class T> void reserve_input_slot(ChunkedHistory<T>& values,std::size_t other_bytes) {
  if(values.size()<values.capacity())return;
  admit_metadata((static_cast<long double>(values.capacity())+ChunkedHistory<T>::kChunk)*sizeof(T)+other_bytes);
}
template<class T> void reserve_input_slot(std::vector<T>& values,std::size_t other_bytes) {
  if(values.size()<values.capacity())return;
  const auto capacity=values.capacity()?values.capacity()*2:1;
  // reserve temporarily keeps the old allocation alive while moving its records.
  admit_metadata((static_cast<long double>(capacity)+values.capacity())*sizeof(T)+other_bytes);
  values.reserve(capacity);
}
std::array<std::uint32_t,3> birth_increment(double product) {
  const double whole=std::floor(product), fraction=product-whole;
  const double scaled=std::ldexp(fraction,32), high=std::floor(scaled);
  const double low_scaled=std::ldexp(scaled-high,32), low_floor=std::floor(low_scaled);
  const auto low=std::uint64_t(low_floor)+std::uint64_t(low_scaled-low_floor>.5 ||
      (low_scaled-low_floor==.5 && std::fmod(low_floor,2.)!=0));
  const auto combined=std::uint64_t(high)+(low>>32);
  return {std::uint32_t(whole)+(std::uint32_t(combined>>32)),std::uint32_t(combined),std::uint32_t(low)};
}
// Even births and branch fans of `run` (Particle3DBranching): Even on a Line, an outline or
// Shape Particles, Branches there and on Object Edges; nothing when neither applies.
std::optional<Particle3DBranching> particle_3d_run_branching(const Particle3DIntent& settings,const Particle3DRun& run,bool object_edges) {
  const bool lined=particle_3d_lined(run.shape,run.emit_from==Particle3DEmitFrom::stroke);
  const bool even=lined && settings.distribution==Particle3DDistribution::even;
  const auto branches=std::uint32_t(std::clamp(settings.branches,1.,8.));
  const bool fanned=(lined || object_edges) && branches>1;
  if(!even && !fanned)return std::nullopt;
  constexpr double radians=std::numbers::pi/180;
  Particle3DBranching result{.even=even,.branches=fanned?branches:1U,.spacing=float(settings.spacing),
      .jitter=float(std::clamp(settings.spacing_jitter,0.,1.)),.angle=float(settings.branch_angle*radians),
      .angle_variation=float(settings.branch_angle_variation*radians),.roll=float(settings.branch_roll*radians),
      .roll_variation=float(settings.branch_roll_variation*radians)};
  if(even && run.shape!=Particle3DEmitterShape::particles) {
    // The length the points share, in emitter units (a Shape table's header word 7).
    double length=0;
    if(run.shape==Particle3DEmitterShape::line)length=run.width;
    else if(run.shape==Particle3DEmitterShape::rectangle)length=2.*(double(run.width)+double(run.height));
    else if(run.shape==Particle3DEmitterShape::disc)length=2.*std::numbers::pi*run.radius;
    else if(run.source && run.source->words.size()>7)length=std::bit_cast<float>(run.source->words[7]);
    const double points=std::floor(length/std::max(settings.spacing,.5));
    result.points=std::uint32_t(std::clamp(std::isfinite(points)?points:1.,1.,double(kParticle3DEvenPoints)));
  }
  return result;
}
} // namespace
Particle3DIntent particle_3d_sample(const Document& document, const GroupIntent& group, double frame) {
  auto result = *group.particles_3d;
  if(const auto* track=document.find_raw_only_animation_track(group.id,kParticle3DSpace);track && track->enabled)
    if(const auto value=sample_track(*track,frame))
      if(const auto* mode=std::get_if<std::int64_t>(&*value);mode && *mode>=0 && *mode<=1)result.space=Particle3DSpace(*mode);
  const auto step=[&]<class T>(std::string_view id,T& member) {
    const auto* track=document.find_raw_only_animation_track(group.id,id);if(!track || !track->enabled)return;
    const auto value=sample_track(*track,frame);if(!value)return;
    if constexpr(std::is_same_v<T,bool>) {if(const auto* flag=std::get_if<bool>(&*value))member=*flag;}
    else if(const auto* name=std::get_if<std::string>(&*value)) {
      const auto pick=[&](const auto& names){const auto found=std::ranges::find(names,*name);
        if(found!=names.end())member=T(found-names.begin());};
      if constexpr(std::is_same_v<T,Particle3DShape>)pick(kParticle3DShapes);
      else if constexpr(std::is_same_v<T,Particle3DBlend>)pick(kParticle3DBlends);
      else if constexpr(std::is_same_v<T,Particle3DKaleidoscopeMirror>)pick(kParticle3DKaleidoscopeMirrors);
      else if constexpr(std::is_same_v<T,Particle3DKaleidoscopeRadial>)pick(kParticle3DKaleidoscopeRadials);
      else if constexpr(std::is_same_v<T,Particle3DKaleidoscopeAxis>)pick(kParticle3DKaleidoscopeAxes);
      else if constexpr(std::is_same_v<T,Particle3DEmitterShape>)pick(kParticle3DEmitterShapes);
      else if constexpr(std::is_same_v<T,Particle3DDirection>)pick(kParticle3DDirections);
      else if constexpr(std::is_same_v<T,Particle3DEmission>)pick(kParticle3DEmissions);
      else if constexpr(std::is_same_v<T,Particle3DShutter>)pick(kParticle3DShutters);
      else if constexpr(std::is_same_v<T,Particle3DColliderShape>)pick(kParticle3DColliderShapes);
      else if constexpr(std::is_same_v<T,Particle3DCollideSide>)pick(kParticle3DCollideSides);
      else if constexpr(std::is_same_v<T,Particle3DCollision>)pick(kParticle3DCollisions);
      else if constexpr(std::is_same_v<T,Particle3DSpeedMode>)pick(kParticle3DSpeedModes);
      else if constexpr(std::is_same_v<T,Particle3DKillMode>)pick(kParticle3DKillModes);
      else if constexpr(std::is_same_v<T,Particle3DSpinAxis>)pick(kParticle3DSpinAxes);
      else if constexpr(std::is_same_v<T,Particle3DAlignAxis>)pick(kParticle3DAlignAxes);
      else if constexpr(std::is_same_v<T,Particle3DFollowEnd>)pick(kParticle3DFollowEnds);
      else if constexpr(std::is_same_v<T,Particle3DSpriteTiming>)pick(kParticle3DSpriteTimings);
      else if constexpr(std::is_same_v<T,Particle3DSpritePick>)pick(kParticle3DSpritePicks);
      else if constexpr(std::is_same_v<T,Particle3DTrailColor>)pick(kParticle3DTrailColors);
      else if constexpr(std::is_same_v<T,Particle3DConnectColor>)pick(kParticle3DConnectColors);
      else if constexpr(std::is_same_v<T,Particle3DNeighbourMode>)pick(kParticle3DNeighbourModes);
      else if constexpr(std::is_same_v<T,Particle3DNeighbours>)pick(kParticle3DNeighbourScopes);
      else if constexpr(std::is_same_v<T,Particle3DConditionProperty>)pick(kParticle3DConditionProperties);
      else if constexpr(std::is_same_v<T,Particle3DExtract>)pick(kParticle3DExtracts);
      else if constexpr(std::is_same_v<T,Particle3DComparison>)pick(kParticle3DComparisons);
      else if constexpr(std::is_same_v<T,Particle3DCombine>)pick(kParticle3DCombines);
      else if constexpr(std::is_same_v<T,Particle3DImageWeight>)pick(kParticle3DImageWeights);
      else if constexpr(std::is_same_v<T,Particle3DObjectEmit>)pick(kParticle3DObjectEmits);
      else if constexpr(std::is_same_v<T,Particle3DObjectFill>)pick(kParticle3DObjectFills);
      else if constexpr(std::is_same_v<T,Particle3DGridChange>)pick(kParticle3DGridChanges);
      else if constexpr(std::is_same_v<T,Particle3DGridPlane>)pick(kParticle3DGridPlanes);
      else if constexpr(std::is_same_v<T,Particle3DGridTurn>)pick(kParticle3DGridTurns);
      else if constexpr(std::is_same_v<T,Particle3DAvoidResponse>)pick(kParticle3DAvoidResponses);
      else if constexpr(std::is_same_v<T,Particle3DAvoidBlocked>)pick(kParticle3DAvoidBlockedModes);
      else if constexpr(std::is_same_v<T,Particle3DFormOperation>)pick(kParticle3DFormOperations);
      else if constexpr(std::is_same_v<T,Particle3DFormDistribution>)pick(kParticle3DFormDistributions);
      else if constexpr(std::is_same_v<T,Particle3DDistribution>)pick(kParticle3DDistributions);
      else if constexpr(std::is_same_v<T,Particle3DFormApproach>)pick(kParticle3DFormApproaches);
      else if constexpr(std::is_same_v<T,Particle3DFormArrival>)pick(kParticle3DFormArrivals);
      else pick(kParticle3DEmitFroms);
    }
  };
  if(particle_3d_has_appearance(result.role)) {
    step(kParticle3DShape,result.look_shape);step(kParticle3DBlend,result.look_blend);step(kParticle3DSpritePick,result.sprite_pick);
    step(kParticle3DCastShadows,result.cast_shadows);step(kParticle3DReceiveShadows,result.receive_shadows);
  }
  if(result.role==Particle3DRole::group)step(kParticle3DOverrideAppearance,result.override_appearance);
  if(particle_3d_emitter(result.role)) {step(kParticle3DEmitterShape,result.emitter_shape);step(kParticle3DEmitFrom,result.emit_from);}
  if(result.role==Particle3DRole::system) {
    step(kParticle3DVisibility,result.visibility);step(kParticle3DMotionBlur,result.motion_blur);step(kParticle3DFog,result.fog);step(kParticle3DShutter,result.shutter);
  }
  if(particle_3d_emitter(result.role)) {
    step(kParticle3DDirection,result.direction);step(kParticle3DEmission,result.emission);
    step(kParticle3DInheritColor,result.inherit_color);step(kParticle3DImageWeight,result.image_weight);
    step(kParticle3DObjectEmit,result.object_emit);step(kParticle3DObjectFill,result.object_fill);
    step(kParticle3DDistribution,result.distribution);
  }
  if(result.role==Particle3DRole::collide) {
    step(kParticle3DColliderShape,result.collide_shape);step(kParticle3DCollideSide,result.collide_side);step(kParticle3DCollision,result.collision);
  }
  if(result.role==Particle3DRole::speed)step(kParticle3DSpeedMode,result.speed_mode);
  if(result.role==Particle3DRole::kill) {
    step(kParticle3DKillMode,result.kill_mode);step(kParticle3DKillShape,result.kill_shape);step(kParticle3DKillSide,result.kill_side);
  }
  if(result.role==Particle3DRole::spin)step(kParticle3DSpinAxis,result.spin_axis);
  if(result.role==Particle3DRole::align)step(kParticle3DAlignAxis,result.align_axis);
  if(result.role==Particle3DRole::follow)step(kParticle3DFollowEnd,result.follow_end);
  if(result.role==Particle3DRole::grid_flow) {
    step(kParticle3DGridChange,result.grid_change);
    step(kParticle3DGridPlane,result.grid_plane);
    step(kParticle3DGridTurn,result.grid_turn);
    step(kParticle3DGridSnap,result.grid_snap);
  }
  if(result.role==Particle3DRole::avoid) {
    step(kParticle3DAvoidResponse,result.avoid_response);
    step(kParticle3DAvoidBlocked,result.avoid_blocked);
    step(kParticle3DAvoidOwn,result.avoid_own);
    step(kParticle3DAvoidTrails,result.avoid_trails);
  }
  if(result.role==Particle3DRole::surface_follow) {
    step(kParticle3DSurfaceMovement,result.surface_movement);
    step(kParticle3DSurfaceSeparate,result.surface_separate);
  }
  if(result.role==Particle3DRole::form) {
    step(kParticle3DFormOperation,result.form_operation);
    step(kParticle3DFormDistribution,result.form_distribution);
    step(kParticle3DFormApproach,result.form_approach);
    step(kParticle3DFormArrival,result.form_arrival);
    step(kParticle3DFormBraking,result.form_braking);
    step(kParticle3DFormAlign,result.form_align);
  }
  if(result.role==Particle3DRole::sprite)step(kParticle3DSpriteTiming,result.sprite_timing);
  if(result.role==Particle3DRole::trail){step(kParticle3DTrailBlend,result.trail_blend);step(kParticle3DTrailColor,result.trail_color);}
  if(result.role==Particle3DRole::connect) {
    step(kParticle3DConnectBlend,result.connect_blend);
    step(kParticle3DConnectColor,result.connect_color_mode);
    step(kParticle3DConnectFade,result.connect_fade);
  }
  if(result.role==Particle3DRole::kaleidoscope) {
    step(kParticle3DKaleidoscopeMirrorX,result.kaleidoscope_mirror[0]);
    step(kParticle3DKaleidoscopeMirrorY,result.kaleidoscope_mirror[1]);
    step(kParticle3DKaleidoscopeMirrorZ,result.kaleidoscope_mirror[2]);
    step(kParticle3DKaleidoscopeRadial,result.kaleidoscope_radial);
    step(kParticle3DKaleidoscopeAxis,result.kaleidoscope_axis);
    step(kParticle3DKaleidoscopeAlternate,result.kaleidoscope_alternate);
  }
  if(result.role==Particle3DRole::repel || result.role==Particle3DRole::flock) {
    step(kParticle3DNeighbourMode,result.neighbour_mode);step(kParticle3DNeighbours,result.neighbours);
  }
  if(result.role==Particle3DRole::condition) {
    step(kParticle3DConditionProperty,result.condition_property);step(kParticle3DConditionExtract,result.condition_extract);
    step(kParticle3DConditionComparison,result.condition_comparison);step(kParticle3DConditionCombine,result.condition_combine);
    step(kParticle3DConditionBypass,result.condition_bypass);
  }
  for (const auto& field : kParticle3DNumbers) {
    if (!particle_3d_property_applies(field,result.role)) continue;
    const auto* track = document.find_raw_only_animation_track(group.id, field.id);
    if (!track || !track->enabled) continue;
    const auto value = sample_track(*track, frame);
    if (!value) continue;
    if (const auto* number = std::get_if<double>(&*value)) result.*field.member = *number;
    if (const auto* number = std::get_if<std::int64_t>(&*value)) result.*field.member = double(*number);
    result.*field.member = std::clamp(result.*field.member, field.minimum, field.maximum);
    if(field.integral)result.*field.member=std::round(result.*field.member);
  }
  return result;
}
bool particle_3d_enabled_at(const Document& document,const GroupIntent& emitter,double frame) {
  for(auto owner=std::optional{emitter.id};owner;owner=document.parent_of(*owner)) {
    bool enabled=document.enabled_of(*owner).value_or(true);
    if(const auto* track=document.find_raw_only_animation_track(*owner,kNodeEnabled);track && track->enabled)
      if(const auto value=sample_track(*track,frame))
        if(const auto* flag=std::get_if<bool>(&*value))enabled=*flag;
    if(!enabled)return false;
  }
  return true;
}
std::shared_ptr<const Particle3DFrame> particle_3d_frame(const Document& current,
    const Uuid& owner, double frame, const Particle3DHistorySource& source) try {
  const auto* current_system = current.find_group(owner);
  const auto* board = current.owning_artboard(owner);
  if (!current_system || !current_system->particles_3d || current_system->particles_3d->role != Particle3DRole::system || !board) return {};
  const auto camera = output_camera_view(current, *board);
  if (!camera) return {};
  // Simulation inputs read `document`; current-frame appearance reads `current`.
  const auto& document = particle_3d_history_document(current, owner, source);
  const auto* system = document.find_group(owner);
  auto result = std::make_shared<Particle3DFrame>();
  result->owner = owner; result->artboard = board->id;
  result->camera = *camera; result->board_to_world = affine_from(board->transform);
  const auto& timeline = document.timeline(board->id);
  const double fps = timeline.fps;
  result->seconds = frame / fps;
  const auto look = particle_3d_sample(document, *system, frame);
  const auto appearance = particle_3d_sample(current, *current_system, frame);
  result->simulation_start = double(timeline.playback_start) / fps - look.pre_roll;
  // Disk cache (7.7): a baked System shows its stored state; no tick is simulated.
  const auto replay = particle_3d_cache_replay(current, owner, appearance, frame, timeline.playback_start);
  const auto animated_timing=[&](std::string_view property) {
    const auto* track=document.find_raw_only_animation_track(owner,property);return track && track->enabled;
  };
  if(!replay && !animated_timing("particles3d.tick_rate") && !animated_timing("particles3d.substeps")) {
    // Even empty intervals need headers. Reject impossible fixed schedules before
    // constructing millions of ticks; animated schedules are admitted incrementally.
    const long double duration=std::max(0.,result->seconds-result->simulation_start);
    admit_metadata(std::ceil(duration*look.tick_rate*look.substeps)*sizeof(Particle3DForceTick));
  }
  result->size = appearance.size; result->intensity = appearance.intensity;
  result->output_samples = std::uint32_t(appearance.output_samples);
  result->soft_intersection = appearance.soft_intersection / 100;
  result->capacity=std::uint32_t(look.maximum);
  // Each (emitter, group) pair is one GPU population: index 0 is the unused system
  // default, then one per emitter, then the pairs Change Group operators reach. `groups`
  // holds each population's group (or the system), so force targets, operator scopes and
  // appearance share the per-particle index.
  struct Emitter { const GroupIntent* group{}; SpatialMatrix placement; std::uint32_t index{},salt{},membership{}; };
  std::vector<Emitter> emitters;
  std::vector<Uuid> group_ids{owner};
  std::vector<std::pair<Uuid,std::uint32_t>> pending;
  for(auto it=system->children.rbegin();it!=system->children.rend();++it)pending.emplace_back(*it,0);
  while (!pending.empty()) {
    auto [id,membership] = pending.back(); pending.pop_back();
    const auto* group = document.find_group(id);
    if (!group || group->visibility == Visibility::off) continue;
    if (group->particles_3d) {
      if (group->particles_3d->role == Particle3DRole::system) continue;
      if (group->particles_3d->role == Particle3DRole::group) {
        membership=std::uint32_t(group_ids.size());
        reserve_input_slot(group_ids,0);group_ids.push_back(id);
      } else if (particle_3d_emitter(group->particles_3d->role)) {
        if(emitters.size()+1>=(1U<<29))throw std::runtime_error("Too many 3D particle emitters");
        const auto placement=spatial_world(document,id);if(!placement)continue;
        std::uint32_t salt = 2166136261U;
        for (const unsigned char c : id.text()) salt = (salt ^ c) * 16777619U;
        emitters.push_back({group, *placement, std::uint32_t(emitters.size()), salt, membership});
        reserve_input_slot(result->emitters,0);result->emitters.push_back(id);
      }
    }
    for(auto it=group->children.rbegin();it!=group->children.rend();++it)pending.emplace_back(*it,membership);
  }
  std::vector<Particle3DPopulation> populations{{std::numeric_limits<std::uint32_t>::max(),owner}};
  for(const auto& emitter:emitters)populations.push_back({emitter.index,group_ids[emitter.membership]});
  populations=particle_3d_populations(document,owner,std::move(populations));
  result->groups.reserve(populations.size());
  for(const auto& population:populations)result->groups.push_back(population.group);
  // Color components sample through the shared ordered application path once per
  // output frame; they never enter simulation inputs or checkpoint identity.
  std::vector<AnimationSample> color_samples;std::vector<Uuid> color_owners;
  for(const auto& track:current.raw_only_animation_tracks())
    if(track.enabled && (track.property==kParticle3DColor || track.property.starts_with("particles3d.look_color.component.") ||
        track.property==kParticle3DFogColor || track.property.starts_with("particles3d.fog_color.component.") ||
        track.property==kParticle3DConnectLineColor || track.property.starts_with("particles3d.connect_color.component.") ||
        track.property.starts_with("particles3d.look_life.stop.") || track.property.starts_with("profile.particle-size-life.") ||
        track.property.starts_with("profile.particle-opacity-life.") || track.property.starts_with("particles3d.trail_gradient.stop.") ||
        track.property.starts_with("profile.particle-trail-width.") || track.property.starts_with("profile.particle-trail-opacity.")))
      if(const auto value=sample_track(track,frame)) {
        color_samples.push_back({track.id,track.owner,track.property,*value});color_owners.push_back(track.owner);
      }
  std::optional<Document> colors;
  if(!color_samples.empty()) {
    colors=current;apply_animation_samples(*colors,color_samples,current.mutation_revision(),color_owners);
  }
  // Depth Fog takes its color from the samples above, like Look colors.
  if(appearance.fog) {
    const auto* sampled_system=colors?colors->find_group(owner):nullptr;
    result->fog_color=sampled_system && sampled_system->particles_3d?sampled_system->particles_3d->fog_color:appearance.fog_color;
    result->fog_near=appearance.fog_near;result->fog_far=appearance.fog_far;result->fog_amount=appearance.fog_amount;
  }
  admit_metadata(static_cast<long double>(result->groups.size())*sizeof(Particle3DLook));
  // System render settings apply to every population (decision D5).
  Particle3DLook fallback{appearance.size,appearance.intensity};
  fallback.visibility=appearance.visibility;fallback.motion_blur=appearance.motion_blur;
  fallback.visibility_depths={appearance.near_vanish,appearance.near_fade,appearance.far_fade,appearance.far_vanish};
  result->looks.assign(result->groups.size(),fallback);
  std::unique_ptr<Particle3DShapeCapture> sprite_capture;
  std::unordered_map<Uuid,std::shared_ptr<const Particle3DSprite>> sprites; // Group overrides share one capture.
  // Each population's appearance owner, for its Material once the stable origin is known.
  std::vector<Uuid> appearance_owners(result->groups.size());
  for(std::size_t population=1;population<result->groups.size();++population) {
    // The emitter's appearance, or its group's when that group overrides it.
    const auto* group=current.find_group(emitters[populations[population].emitter].group->id);
    if(const auto* member=current.find_group(result->groups[population]);member && member->particles_3d &&
        member->particles_3d->role==Particle3DRole::group && particle_3d_sample(current,*member,frame).override_appearance)group=member;
    if(!group || !group->particles_3d || !particle_3d_has_appearance(group->particles_3d->role))continue;
    const auto value=particle_3d_sample(current,*group,frame);
    const auto& sampled=colors?*colors->find_group(group->id)->particles_3d:value;
    appearance_owners[population]=group->id;
    auto& look_value=result->looks[population];
    look_value.size=value.size;look_value.intensity=value.intensity;look_value.opacity=value.opacity;
    look_value.shape=value.look_shape;look_value.color=sampled.look_color;look_value.blend=value.look_blend;
    look_value.size_variation=value.size_variation;look_value.opacity_variation=value.opacity_variation;
    look_value.hue_variation=value.hue_variation;
    look_value.streak_length=value.streak_length;look_value.streak_max_length=value.streak_max_length;
    look_value.sprite_pick=value.sprite_pick;look_value.sprite_seed=std::uint32_t(value.sprite_seed);
    look_value.light_response=value.light_response;look_value.roundness=value.roundness;
    look_value.translucency=value.translucency;
    look_value.cast_shadows=value.cast_shadows;look_value.receive_shadows=value.receive_shadows;
    look_value.shadow_density=value.shadow_density;
    if(particle_3d_textured(value.look_shape)) {
      // Every enabled, visible Sprite object directly inside the appearance owner, top row first.
      for(const auto& child:group->children) {
        const auto* sprite=current.find_group(child);
        if(!sprite || !sprite->particles_3d || sprite->particles_3d->role!=Particle3DRole::sprite ||
            !particle_3d_enabled_at(current,*sprite,frame) || sprite->visibility==Visibility::off)continue;
        auto found=sprites.find(child);
        if(found==sprites.end()) {
          if(!sprite_capture)sprite_capture=std::make_unique<Particle3DShapeCapture>();
          found=sprites.emplace(child,particle_3d_retained_sprite(current,child,{sprite_capture.get(),source.authored,frame})).first;
        }
        // A Sprite without artwork is not picked.
        if(!found->second)continue;
        const auto settings=particle_3d_sample(current,*sprite,frame);
        look_value.sprites.push_back({found->second,settings.sprite_timing,fps});
      }
    }
    if(value.look_shape==Particle3DShape::object) {
      // Every 3D object nested directly in the appearance owner, top row first (8.7).
      if(!sprite_capture)sprite_capture=std::make_unique<Particle3DShapeCapture>();
      look_value.objects=particle_3d_object_shapes(current,*group,result->seconds,{sprite_capture.get(),source.authored,frame});
    }
    auto stops=sampled.look_color_life;
    std::stable_sort(stops.begin(),stops.end(),[](const auto& a,const auto& b){return a.offset<b.offset;});
    for(std::size_t i=0;i<look_value.life.size();++i) {
      const double age=double(i)/double(look_value.life.size()-1);
      auto& entry=look_value.life[i];
      entry.size=float(evaluate_spline_profile(sampled.look_size_life,age).value_or(1));
      entry.opacity=float(evaluate_spline_profile(sampled.look_opacity_life,age).value_or(1));
      const auto upper=std::upper_bound(stops.begin(),stops.end(),age,[](double t,const auto& stop){return t<stop.offset;});
      Color color=upper==stops.begin()?stops.front().color:stops.back().color;
      if(upper!=stops.begin() && upper!=stops.end()) {
        const auto& lower=*(upper-1);
        color=interpolate_gradient_color(lower.color,upper->color,
            gradient_stop_blend(*upper,(age-lower.offset)/(upper->offset-lower.offset)),BlendColorSpace::linear_srgb);
      }
      const auto linear=color_in_space(color,ColorSpace::linear_srgb);
      entry.color={float(linear.red),float(linear.green),float(linear.blue),float(linear.alpha)};
    }
  }
  // Lighting (8.6): the 3D Layer's lights and environment, gathered only while a population is
  // lit, so Light Response 0% neither gathers nor hashes them.
  if(std::ranges::any_of(result->looks,[](const Particle3DLook& look){return look.light_response>0;}) &&
      layer_3d_enclosing(current,owner)) {
    result->lit=true;
    result->lights=layer_3d_frame_lights(current,owner);
    result->environment=layer_3d_frame_environment(current,owner);
  }
  // Shadows (8.6, P3D-006 B): a population casting (Normal blend, Cast Shadows, Shadow Density
  // above 0, lit or not) or reading (lit, Receive Shadows) needs the layer's Area Lights.
  const bool casts=std::ranges::any_of(result->looks,[](const Particle3DLook& look){
    return look.cast_shadows && look.shadow_density>0 && look.blend==Particle3DBlend::normal;});
  const bool receives=result->lit && std::ranges::any_of(result->looks,[](const Particle3DLook& look){
    return look.receive_shadows && look.light_response>0;});
  if((casts || receives) && layer_3d_enclosing(current,owner)) {
    if(!result->lit)result->lights=layer_3d_frame_lights(current,owner);
    if(!result->lights.empty())result->shadow_columns=layer_3d_frame_shadow_columns(current,owner);
    // A caster may darken the layer's Shadow Catchers (the renderer picks one per layer).
    if(casts && !result->lights.empty())result->catchers=layer_3d_frame_catchers(current,owner);
  }
  // Timing samples at each integration-step start. A run carries sub-frame births;
  // capacity is released at tick boundaries, in stable hierarchy/emission order.
  std::unordered_set<Uuid> placement_owners;
  for(auto id=std::optional{owner};id;id=document.parent_of(*id))placement_owners.insert(*id);
  for (const auto& emitter : emitters) {
    for (auto id = std::optional{emitter.group->id}; id; id = document.parent_of(*id)) placement_owners.insert(*id);
    // An Image or Object emitter births in its source's frame (4.2).
    if (!emitter.group->particles_3d->source.empty())
      for (auto id = std::optional{emitter.group->particles_3d->source}; id; id = document.parent_of(*id)) placement_owners.insert(*id);
  }
  std::vector<const AnimationTrack*> placement_tracks;
  for (const auto& track : document.raw_only_animation_tracks())
    if (track.enabled && placement_owners.contains(track.owner) &&
        (track.property.starts_with("transform.") || track.property.starts_with("spatial."))) placement_tracks.push_back(&track);
  // Every sample writes the same placement channels, so each slot keeps one
  // detached copy. Copying per tick detached every object array again.
  std::array<std::optional<Document>,3> placements;
  std::vector<AnimationSample> samples;std::vector<Uuid> changed;
  const auto sampled_placement=[&](std::size_t slot,double seconds,bool from_left=false) -> const Document& {
    if(placement_tracks.empty())return document;
    auto& placement=placements[slot];if(!placement)placement=document;
    samples.clear();changed.clear();
    const double at=from_left?std::nextafter(seconds*fps,-INFINITY):seconds*fps;
    for(const auto* track:placement_tracks)if(const auto value=sample_track(*track,at)) {
      samples.push_back({track->id,track->owner,track->property,*value});changed.push_back(track->owner);
    }
    apply_animation_samples(*placement,samples,document.mutation_revision(),changed);return *placement;
  };
  // A retained history of the same inputs supplies every tick it already holds.
  const auto inputs=particle_3d_history_inputs(document,owner);
  auto history=find_particle_3d_history(document,owner,inputs,result->simulation_start);
  if(history && (history->groups!=result->groups || history->emitters!=result->emitters))history.reset();
  const bool found_history=history.has_value();
  if(history)result->origin=history->origin;
  else {
    const auto& initial_document=sampled_placement(0,result->simulation_start);
    result->origin=spatial_world(initial_document,owner).value_or(SpatialMatrix{}).map({});
    if(!emitters.empty()) {
      result->origin={};
      for(const auto& emitter:emitters) {
        const auto point=spatial_world(initial_document,emitter.group->id).value_or(emitter.placement).map({});
        result->origin.x+=point.x/double(emitters.size());result->origin.y+=point.y/double(emitters.size());
        result->origin.z+=point.z/double(emitters.size());
      }
    }
    history.emplace();history->source=std::make_shared<const Document>(document);history->owner=owner;
    history->inputs=inputs;history->simulation_start=result->simulation_start;history->origin=result->origin;
    history->groups=result->groups;history->emitters=result->emitters;
    static std::atomic<std::uint64_t> serials{0};history->serial=++serials;
  }
  result->history=history->serial;
  if(replay)result->origin=replay->file->layout().origin;
  // Materials on particles (shader-graph.md 4.3): current-frame look only, never a simulation input.
  particle_3d_look_materials(current,owner,frame,result->origin,appearance_owners,result->looks);
  auto world_origin=SpatialMatrix{};
  world_origin.m[3]=result->origin.x;world_origin.m[7]=result->origin.y;world_origin.m[11]=result->origin.z;
  const auto relative_system=[&](const Document& placed) {
    auto matrix=spatial_world(placed,owner).value_or(SpatialMatrix{});
    matrix.m[3]-=result->origin.x;matrix.m[7]-=result->origin.y;matrix.m[11]-=result->origin.z;return matrix;
  };
  const auto checked_inverse=[](SpatialMatrix matrix) {
    const auto result=inverse(matrix);
    if(!result)throw std::runtime_error("3D Particle System Local Simulation Space requires an invertible system and parent transform. Remove zero scale at this time.");
    return *result;
  };
  const std::size_t base_payload=(result->emitters.capacity()+result->groups.capacity())*sizeof(Uuid)+result->looks.capacity()*sizeof(Particle3DLook);
  admit_metadata(static_cast<long double>(base_payload));
  // Ticks start at canonical cursors, independent of the output time: this frame
  // holds the retained ticks starting before it, then evaluates only later ones.
  const double ticks_end=(replay?result->simulation_start:result->seconds)-1e-12;
  const auto& retained_states=std::as_const(history->states);
  const auto cursor_at=[&](std::size_t tick) {
    return tick?retained_states[tick-1].next_cursor:static_cast<long double>(result->simulation_start);
  };
  std::size_t reused{},retained_count=history->ticks.size();
  for(std::size_t high=retained_count;reused<high;) {
    const auto middle=(reused+high)/2;
    if(cursor_at(middle)<ticks_end)reused=middle+1;else high=middle;
  }
  result->force_ticks=history->ticks.prefix(reused);
  result->runs=history->runs.prefix(reused?retained_states[reused-1].runs_end:0);
  auto states=history->states.prefix(reused);
  std::uint32_t tick_maximum=reused?retained_states[reused-1].maximum:0;
  std::size_t force_payload_bytes=base_payload+(reused?retained_states[reused-1].payload:0);
  result->capacity=std::max(result->capacity,tick_maximum);
  {
    const auto& ticks=std::as_const(result->force_ticks);
    std::size_t low{},high=reused;
    while(low<high) {const auto middle=(low+high)/2;if(ticks[middle].end<=result->seconds+1e-10)low=middle+1;else high=middle;}
    result->completed_ticks=std::uint32_t(low);
  }
  // VECTO_PARTICLE_DRAW_TRACE: which simulation history this frame continues and how much of it.
  if(particle_draw_trace_on())
    std::fprintf(stderr,"particle-frame owner=%s t=%.4f history=%llu %s reused_ticks=%zu of %zu revision=%llu\n",
        owner.text().substr(0,13).c_str(),result->seconds,static_cast<unsigned long long>(result->history),
        found_history?"retained":"new",reused,retained_count,static_cast<unsigned long long>(document.mutation_revision()));
  admit_metadata(force_payload_bytes+static_cast<long double>(result->runs.capacity())*sizeof(Particle3DRun)+
      static_cast<long double>(result->force_ticks.capacity())*sizeof(Particle3DForceTick));
  Particle3DForceSampler force_sampler(document,owner);
  Particle3DOperatorSampler operator_sampler(document,owner,populations,fps);
  Particle3DFieldCompiler field_compiler(document,owner);
  // Any key may vary the starting rotation, so the state layout holds for the whole history.
  result->grid_flow=operator_sampler.grid_flows();
  result->avoid=operator_sampler.avoids();
  result->form=operator_sampler.forms();
  result->oriented=operator_sampler.turns() || std::ranges::any_of(emitters,[&](const Emitter& emitter) {
    const auto* track=document.find_raw_only_animation_track(emitter.group->id,"particles3d.rotation_variation");
    return emitter.group->particles_3d->rotation_variation>0 || (track && track->enabled);
  });
  // Event marks and inherited color (7.6) whenever an emitter is or is keyed to Shape
  // Particles; Image emitters (4.2) keep their pixel colours in the same channels, Object
  // emitters their source colours with Inherit Color.
  result->events=std::ranges::any_of(emitters,[&](const Emitter& emitter) {
    const auto* track=document.find_raw_only_animation_track(emitter.group->id,kParticle3DEmitterShape);
    const auto* inherit=document.find_raw_only_animation_track(emitter.group->id,kParticle3DInheritColor);
    const auto shape=emitter.group->particles_3d->emitter_shape;
    const bool colors=emitter.group->particles_3d->inherit_color || (inherit && inherit->enabled);
    return shape==Particle3DEmitterShape::particles || shape==Particle3DEmitterShape::image ||
        (colors && shape==Particle3DEmitterShape::object) || (track && track->enabled &&
        std::ranges::any_of(track->keys,[&](const AnimationKey& key) {
          return key.value==AnimationValue{std::string("particles")} || key.value==AnimationValue{std::string("image")} ||
              (colors && key.value==AnimationValue{std::string("object")});
        }));
  });
  // Emit From Splats (gaussian-splats.md 8): births read one capture's records per system, the
  // first Splats-mode emitter's (others with another capture birth nothing). Their particles
  // inherit colour (event channels), turn (orientation) and covariance (channels 19-20).
  for (const auto& emitter : emitters) {
    const auto& value = *emitter.group->particles_3d;
    const auto* track = document.find_raw_only_animation_track(emitter.group->id, kParticle3DObjectEmit);
    const bool keyed = track && track->enabled && std::ranges::any_of(track->keys, [](const AnimationKey& key) {
      return key.value == AnimationValue{std::string("splats")};
    });
    const auto* image = value.source.empty() ? nullptr : document.raster.find_image(value.source);
    if ((value.object_emit != Particle3DObjectEmit::splats && !keyed) || !image || !image->splat || !image->splat_source)
      continue;
    result->splat_births = image->splat_source;
    break;
  }
  if (result->splat_births) {
    result->events = true;
    result->oriented = true;
  }
  // Distance travelled (7.6): an Even Shape Particles emitter spawns by its Source particles'
  // travel, so particles carry it whenever an emitter is or is keyed to Even.
  result->travel = result->events && std::ranges::any_of(emitters, [&](const Emitter& emitter) {
    const auto* track = document.find_raw_only_animation_track(emitter.group->id, kParticle3DDistribution);
    return emitter.group->particles_3d->distribution == Particle3DDistribution::even || (track && track->enabled);
  });
  std::vector<std::shared_ptr<const Particle3DShapeSource>> splat_tables(emitters.size());
  std::vector<std::shared_ptr<const Particle3DEventBirth>> event_births(emitters.size());
  std::vector<std::array<double,3>> step_births; // Birth start, count and spacing of each run in a step.
  // Shape-mode sources (4.2): nested shapes sampled at each step start when animated,
  // else read once. Unchanged geometry keeps its table, shared with retained runs.
  // Evaluated branches (text, modifiers, generators) are captured at the step's frame;
  // a static one continues a retained history with that history's table.
  struct ShapeState final {
    bool scanned{},animated{},evaluated{};std::vector<Uuid> owners;
    std::shared_ptr<const Particle3DShapeSource> last;
    std::array<std::shared_ptr<const Particle3DShapeSource>,2> still;std::array<bool,2> built{};
  };
  std::vector<ShapeState> shape_states(emitters.size());
  std::unique_ptr<Particle3DShapeCapture> shape_capture;
  {
    const auto& runs=std::as_const(result->runs);const auto last_tick=runs.size()?runs[runs.size()-1].tick:0;
    for(auto r=runs.size();r-->0 && runs[r].tick+1>=last_tick;)
      if(runs[r].source && runs[r].emitter<shape_states.size() && !shape_states[runs[r].emitter].last)shape_states[runs[r].emitter].last=runs[r].source;
  }
  // Object sources that are 2D branches or Solids (4.2), seeded like Shape sources.
  std::vector<Particle3DObjectBranch> object_branches(emitters.size());
  for(std::size_t e=0;e<emitters.size();++e)object_branches[e].last=shape_states[e].last;
  const auto shape_source=[&](const auto& emitter,Particle3DEmitFrom from,double at) {
    auto& state=shape_states[emitter.index];
    if(!state.scanned) {
      state.scanned=true;state.owners=particle_3d_shape_owners(document,emitter.group->id);
      const std::unordered_set<Uuid> owners(state.owners.begin(),state.owners.end());
      state.evaluated=particle_3d_shape_evaluated(document,emitter.group->id);
      state.animated=std::ranges::any_of(document.raw_only_animation_tracks(),[&](const AnimationTrack& track){return track.enabled && owners.contains(track.owner);}) ||
          (state.evaluated && particle_3d_shape_time_driven(document,state.owners));
    }
    if(state.evaluated && !shape_capture)shape_capture=std::make_unique<Particle3DShapeCapture>();
    const Particle3DShapeContext context{shape_capture.get(),&document,at*fps};
    const auto limit=kInputMetadataLimit-std::min<std::size_t>(kInputMetadataLimit,force_payload_bytes+
        result->force_ticks.capacity()*sizeof(Particle3DForceTick)+result->runs.capacity()*sizeof(Particle3DRun));
    std::shared_ptr<const Particle3DShapeSource> source;
    if(state.animated) {
      const auto sampled=sampled_owners_at_frame(document,at*fps,state.owners);
      source=particle_3d_shape_source(*sampled,emitter.group->id,from,state.last,limit,context);
    } else {
      auto& slot=state.still[std::size_t(from)];
      // Equal history inputs mean an equal static evaluation: keep the retained table.
      const bool retained=state.evaluated && state.last && state.last->words.size()>5 && state.last->words[5]==0U &&
          state.last->words[1]==(from==Particle3DEmitFrom::fill?0U:1U);
      if(!state.built[std::size_t(from)]) {
        slot=retained?state.last:particle_3d_shape_source(document,emitter.group->id,from,state.last,limit,context);
        state.built[std::size_t(from)]=true;
      }
      source=slot;
    }
    if(source && source!=state.last) {
      force_payload_bytes+=source->words.size()*sizeof(std::uint32_t);
      admit_metadata(static_cast<long double>(force_payload_bytes)+result->force_ticks.capacity()*sizeof(Particle3DForceTick)+
          result->runs.capacity()*sizeof(Particle3DRun));
    }
    if(source)state.last=source;
    return source;
  };
  // Image tables (4.2) depend only on the source's pixels and the weight: one per pair and
  // build, the same object across builds while unchanged (particle_3d_image_source).
  std::vector<std::pair<std::pair<Uuid,Particle3DImageWeight>,std::shared_ptr<const Particle3DShapeSource>>> image_tables;
  std::vector<const Particle3DShapeSource*> counted_images;
  {
    const auto& runs=std::as_const(result->runs);const auto last_tick=runs.size()?runs[runs.size()-1].tick:0;
    for(auto r=runs.size();r-->0 && runs[r].tick+1>=last_tick;)
      if(runs[r].source && runs[r].shape==Particle3DEmitterShape::image)counted_images.push_back(runs[r].source.get());
  }
  const auto image_source=[&](const Uuid& picture,Particle3DImageWeight weight) {
    const auto key=std::pair{picture,weight};
    if(const auto found=std::ranges::find(image_tables,key,&decltype(image_tables)::value_type::first);found!=image_tables.end())
      return found->second;
    const auto limit=kInputMetadataLimit-std::min<std::size_t>(kInputMetadataLimit,force_payload_bytes+
        result->force_ticks.capacity()*sizeof(Particle3DForceTick)+result->runs.capacity()*sizeof(Particle3DRun));
    auto table=particle_3d_image_source(document,picture,weight,source.images,limit);
    // A table the retained history's last runs hold was counted when they were made.
    if(table && std::ranges::find(counted_images,table.get())==counted_images.end()) {
      counted_images.push_back(table.get());
      force_payload_bytes+=table->words.size()*sizeof(std::uint32_t);
      admit_metadata(static_cast<long double>(force_payload_bytes)+result->force_ticks.capacity()*sizeof(Particle3DForceTick)+
          result->runs.capacity()*sizeof(Particle3DRun));
    }
    image_tables.emplace_back(key,table);
    return table;
  };
  // Object tables (4.2) depend on the model and Object Emit: one per pair and build, retained
  // across builds (particle_3d_object_source). Poses are per emitter and step, shared while
  // the model holds still.
  struct ObjectKey final {
    Uuid model;
    Particle3DObjectEmit emit{};
    Particle3DObjectVolume volume;
    bool colors{};
    bool operator==(const ObjectKey&) const = default;
  };
  std::vector<std::pair<ObjectKey,std::shared_ptr<const Particle3DShapeSource>>> object_tables;
  std::vector<const Particle3DShapeSource*> counted_objects;
  std::vector<std::shared_ptr<const Particle3DShapeSource>> object_poses(emitters.size());
  std::vector<std::shared_ptr<const Particle3DRunExtras>> run_extras(emitters.size()); // Shared while unchanged.
  {
    const auto& runs=std::as_const(result->runs);const auto last_tick=runs.size()?runs[runs.size()-1].tick:0;
    for(auto r=runs.size();r-->0 && runs[r].tick+1>=last_tick;)if(runs[r].source && runs[r].shape==Particle3DEmitterShape::object) {
      counted_objects.push_back(runs[r].source.get());
      if(runs[r].emitter<object_poses.size() && !object_poses[runs[r].emitter])object_poses[runs[r].emitter]=runs[r].pose();
    }
  }
  const auto remaining=[&] {
    return kInputMetadataLimit-std::min<std::size_t>(kInputMetadataLimit,force_payload_bytes+
        result->force_ticks.capacity()*sizeof(Particle3DForceTick)+result->runs.capacity()*sizeof(Particle3DRun));
  };
  const auto count_words=[&](const Particle3DShapeSource& words) {
    force_payload_bytes+=words.words.size()*sizeof(std::uint32_t);
    admit_metadata(static_cast<long double>(force_payload_bytes)+result->force_ticks.capacity()*sizeof(Particle3DForceTick)+
        result->runs.capacity()*sizeof(Particle3DRun));
  };
  const auto object_source=[&](const Uuid& model,Particle3DObjectEmit emit,const Particle3DObjectVolume& volume,bool colors) {
    const auto key=ObjectKey{model,emit,emit==Particle3DObjectEmit::volume?volume:Particle3DObjectVolume{},colors};
    if(const auto found=std::ranges::find(object_tables,key,&decltype(object_tables)::value_type::first);found!=object_tables.end())
      return found->second;
    auto table=particle_3d_object_source(document,model,emit,volume,colors,remaining());
    if(table && std::ranges::find(counted_objects,table.get())==counted_objects.end()) {
      counted_objects.push_back(table.get());count_words(*table);
    }
    object_tables.emplace_back(key,table);
    return table;
  };
  const auto object_pose=[&](std::uint32_t index,const Uuid& model,double from,double to) {
    auto& last=object_poses.at(index);
    auto pose=particle_3d_object_pose(document,model,from,to,last);
    if(pose && pose!=last)count_words(*pose);
    last=pose;
    return pose;
  };
  for (long double cursor=cursor_at(reused); cursor < ticks_end;) {
    const double start=double(cursor);
    const auto settings = particle_3d_sample(document, *system, start * fps);
    const long double interval=1/(static_cast<long double>(settings.tick_rate)*settings.substeps);
    const long double next=next_tick_cursor(cursor,interval,result->simulation_start);
    const double tick=double(interval), end=double(next);
    tick_maximum=std::max(tick_maximum,std::uint32_t(settings.maximum));result->capacity=std::max(result->capacity,tick_maximum);
    reserve_input_slot(result->force_ticks,force_payload_bytes+result->runs.capacity()*sizeof(Particle3DRun));
    const auto& placement=sampled_placement(0,start);
    Particle3DCoordinateFrame coordinates;coordinates.world_from_local=relative_system(placement);
    if(!operator_sampler.empty())operator_sampler.sample(result->origin,start*fps,end*fps,coordinates,
        kInputMetadataLimit-std::min<std::size_t>(kInputMetadataLimit,force_payload_bytes+
            result->force_ticks.capacity()*sizeof(Particle3DForceTick)+result->runs.capacity()*sizeof(Particle3DRun)),&field_compiler);
    auto forces=force_sampler.sample(result->origin,start*fps,tick,result->groups,&operator_sampler,&field_compiler,&coordinates);
    forces.space=settings.space;forces.maximum=std::uint32_t(settings.maximum);
    if(settings.space==Particle3DSpace::local)coordinates.local_from_world=checked_inverse(coordinates.world_from_local);
    if(!result->force_ticks.empty() && *std::as_const(result->force_ticks).back().coordinates==coordinates)
      forces.coordinates=std::as_const(result->force_ticks).back().coordinates;
    else {
      const auto bytes=Particle3DOperatorSampler::bytes(coordinates,
          result->force_ticks.empty()?nullptr:std::as_const(result->force_ticks).back().coordinates.get());
      admit_metadata(static_cast<long double>(force_payload_bytes)+bytes+
          result->force_ticks.capacity()*sizeof(Particle3DForceTick)+result->runs.capacity()*sizeof(Particle3DRun));
      forces.coordinates=std::make_shared<const Particle3DCoordinateFrame>(std::move(coordinates));
      force_payload_bytes+=bytes;
    }
    std::size_t payload=forces.forces.capacity()*sizeof(Particle3DForce);
    for(const auto& force:forces.forces)payload+=force.remap.capacity()*sizeof(force.remap.front())+force.group_weights.capacity()*sizeof(float);
    admit_metadata(static_cast<long double>(force_payload_bytes)+payload+
        result->force_ticks.capacity()*sizeof(Particle3DForceTick)+result->runs.capacity()*sizeof(Particle3DRun));
    force_payload_bytes+=payload;
    forces.start=start;forces.end=end;
    result->force_ticks.push_back(std::move(forces));
    if(end<=result->seconds+1e-10)++result->completed_ticks;
    for (auto& emitter : emitters) {
      if (!particle_3d_enabled_at(document,*emitter.group,start*fps)) continue;
      const auto settings_emitter = particle_3d_sample(document, *emitter.group, start * fps);
      // Births this step: the part of [start,end) inside the Emission window at Birth
      // Rate, or one run per Burst inside the step (interval zero places every birth
      // at its time). Repeats fire every Burst Interval (at least 1 ms) through Emission
      // End; the first Burst at Emission Start always fires.
      step_births.clear();
      if(settings_emitter.emission==Particle3DEmission::burst) {
        const double first=settings_emitter.emission_start;
        const double every=settings_emitter.burst_interval>0?std::max(settings_emitter.burst_interval,1e-3):0;
        std::int64_t k=every>0?std::max<std::int64_t>(0,std::int64_t(std::ceil((start-first)/every))):0;
        while(k>0 && first+double(k-1)*every>=start)--k;
        while(every>0 && first+double(k)*every<start)++k;
        for(double at=first+double(k)*every;at>=start && at<end && (k==0 || at<=settings_emitter.emission_end);at=first+double(++k)*every) {
          if(settings_emitter.burst_count>0) {
            reserve_input_slot(step_births,0);step_births.push_back({at,settings_emitter.burst_count,0});
          }
          if(!(every>0))break;
        }
      } else if(settings_emitter.rate>0) {
        double birth_start=start,stop=end;
        if(settings_emitter.emission==Particle3DEmission::interval) {
          birth_start=std::max(start,settings_emitter.emission_start);stop=std::min(end,settings_emitter.emission_end);
        }
        if(stop>birth_start)step_births.push_back({birth_start,
            settings_emitter.rate*(stop==end && birth_start==start?tick:stop-birth_start),1/settings_emitter.rate});
      }
      // Shape Particles: one run per step; the GPU counts its births from the previous
      // step's Source particles that pass the spawn Condition (7.6). It has no birth motion:
      // children start at their parents.
      const bool events=settings_emitter.emitter_shape==Particle3DEmitterShape::particles;
      if(events) {
        step_births.clear();
        const auto& mode=settings_emitter.emission;
        const bool burst=mode==Particle3DEmission::burst;
        const bool open=mode!=Particle3DEmission::interval || (settings_emitter.emission_start<end && settings_emitter.emission_end>start);
        // Even spawns every Spacing of the parent's travel in place of Birth Rate and Burst Count.
        const bool even=settings_emitter.distribution==Particle3DDistribution::even;
        if(even?open:burst?settings_emitter.burst_count>0:settings_emitter.rate>0 && open)step_births.push_back({start,0,0});
        // A Condition disabled in this step gates nothing, as for the operators nested in it.
        const auto& picked=emitter.group->particles_3d->condition;
        Particle3DEventBirth births{mode,float(settings_emitter.rate),float(settings_emitter.burst_count),
            float(burst && settings_emitter.burst_interval>0?std::max(settings_emitter.burst_interval,1e-3):0.),
            float(settings_emitter.emission_start),float(settings_emitter.emission_end),
            picked.empty()?0U:operator_sampler.condition(picked),emitter.index&31U,settings_emitter.inherit_color,{}};
        auto& shared=event_births[emitter.index];
        births.sources=shared?shared->sources:particle_3d_event_sources(document,populations,owner,
            emitter.group->particles_3d->target,emitter.index,result->emitters);
        if(!shared || *shared!=births)shared=std::make_shared<const Particle3DEventBirth>(std::move(births));
      }
      std::shared_ptr<const Particle3DShapeSource> birth_source;
      if(!step_births.empty() && settings_emitter.emitter_shape==Particle3DEmitterShape::shape) {
        // Without nested area or outline the emitter has nowhere to birth.
        birth_source=shape_source(emitter,settings_emitter.emit_from,start);if(!birth_source)step_births.clear();
      }
      // Image (4.2): births in the picked image's frame, by its pixel weights; none without
      // a source or weight.
      const bool image=settings_emitter.emitter_shape==Particle3DEmitterShape::image;
      const auto& picture=emitter.group->particles_3d->source;
      if(!step_births.empty() && image) {
        birth_source=picture.empty()?nullptr:image_source(picture,settings_emitter.image_weight);
        if(!birth_source)step_births.clear();
      }
      // Object (4.2): births on the picked glTF model in its frame, as it is posed over the
      // step; none without a model or anything to birth on.
      const bool object=settings_emitter.emitter_shape==Particle3DEmitterShape::object;
      const bool sourced=image || object;
      // A picked 2D branch births like Shape mode in its own plane, a Solid on its meshes.
      std::shared_ptr<const Particle3DShapeSource> pose;
      // Volume Grid Spacing is in document pixels as the source is placed now; the lattice is in
      // the source's own frame, so it scales with the source.
      Particle3DObjectVolume volume{.fill=settings_emitter.object_fill};
      if(object && !picture.empty() && settings_emitter.object_emit==Particle3DObjectEmit::volume && volume.fill==Particle3DObjectFill::grid) {
        double scale=1;
        if(const auto world=spatial_world(placement,picture)) {
          const auto& m=world->m;
          scale=std::cbrt(std::abs(m[0]*(m[5]*m[10]-m[6]*m[9])-m[1]*(m[4]*m[10]-m[6]*m[8])+m[2]*(m[4]*m[9]-m[5]*m[8])));
        }
        volume.spacing=float(settings_emitter.object_spacing/(scale>0 && std::isfinite(scale)?scale:1.));
      }
      bool flat=false;
      // A glTF model still loading births nothing yet, rather than on its 2D placeholder.
      const auto* picked_image=object && !picture.empty()?document.raster.find_image(picture):nullptr;
      if(picked_image && picked_image->gltf && !picked_image->gltf_source)step_births.clear();
      const auto* splat_image=object && !picture.empty()?document.raster.find_image(picture):nullptr;
      const bool splat_source=splat_image && splat_image->splat;
      if(splat_source) {
        // Emit From Splats (gaussian-splats.md 8): Burst births Burst Count splats spread over the
        // capture at each burst; the other modes every splat once, at Emission Start (Always: the
        // simulation start). Other Emit From modes birth nothing on a capture.
        const auto& capture=splat_image->splat_source;
        const bool usable=settings_emitter.object_emit==Particle3DObjectEmit::splats && capture && capture==result->splat_births;
        const double total=usable?double(capture->count):0;
        if(settings_emitter.emission==Particle3DEmission::burst) {
          for(auto& birth:step_births)birth[1]=std::min(birth[1],total);
        } else {
          step_births.clear();
          const double first=settings_emitter.emission==Particle3DEmission::interval?settings_emitter.emission_start:
              result->simulation_start;
          if(total>0 && first>=start && first<end)step_births.push_back({first,total,0});
        }
        const auto world=usable?gaussian_splat_world(placement,picture,start):std::nullopt;
        birth_source=world?particle_3d_splat_source(document,picture,*world,splat_tables[emitter.index]):nullptr;
        if(birth_source && birth_source!=splat_tables[emitter.index])count_words(*birth_source);
        if(birth_source)splat_tables[emitter.index]=birth_source;
        std::erase_if(step_births,[](const auto& birth){return !(birth[1]>0);});
        if(!birth_source)step_births.clear();
      } else if(!step_births.empty() && object && !picture.empty() && !particle_3d_object_model(document,picture)) {
        auto& branch=object_branches[emitter.index];
        birth_source=branch.source(document,picture,settings_emitter.object_emit,volume,settings_emitter.inherit_color,start,fps,remaining(),
            shape_capture);
        if(birth_source && birth_source!=branch.last)count_words(*birth_source);
        if(birth_source)branch.last=birth_source;
        flat=birth_source && birth_source->words.at(1)!=3U;
        if(birth_source && !flat) {
          pose=particle_3d_rigid_object_pose();
          if(pose!=object_poses.at(emitter.index))count_words(*pose);
          object_poses[emitter.index]=pose;
        }
        if(!birth_source)step_births.clear();
      } else if(!step_births.empty() && object) {
        birth_source=picture.empty()?nullptr:object_source(picture,settings_emitter.object_emit,volume,settings_emitter.inherit_color);
        if(birth_source)pose=object_pose(emitter.index,picture,start,end);
        if(!birth_source || !pose)step_births.clear();
      }
      if (!step_births.empty()) {
        reserve_input_slot(result->runs,force_payload_bytes+result->force_ticks.capacity()*sizeof(Particle3DForceTick));
        std::shared_ptr<Particle3DBirthMotion> motion;
        if(!placement_tracks.empty() && !events) {
          motion=std::make_shared<Particle3DBirthMotion>();
          std::vector<double> cuts{start,end};
          const auto occupied=[&] {return force_payload_bytes+particle_3d_birth_bytes(*motion)+
              result->force_ticks.capacity()*sizeof(Particle3DForceTick)+result->runs.capacity()*sizeof(Particle3DRun);};
          for(const auto* track:placement_tracks)for(const auto& key:track->keys) {
            const double time=key.frame/fps;if(time>start && time<end) {
              reserve_input_slot(cuts,occupied());cuts.push_back(time);
            }
          }
          std::sort(cuts.begin(),cuts.end());cuts.erase(std::unique(cuts.begin(),cuts.end()),cuts.end());
          admit_metadata(static_cast<long double>(occupied())+cuts.capacity()*sizeof(double)+cuts.size()*sizeof(Particle3DBirthSegment));
          motion->segments.reserve(cuts.size());
          for(std::size_t i=0;i<cuts.size();++i) {
            const double a=cuts[i],b=i+1<cuts.size()?cuts[i+1]:a;
            const auto& first=sampled_placement(1,a);
            // A separate right-side endpoint record gives exact-key births the
            // new Step value. The left sample never ramps across a discontinuity.
            const auto& last=sampled_placement(2,b,b>a);
            const auto* local=settings.space==Particle3DSpace::local && a<end?
                &std::as_const(result->force_ticks).back().coordinates->world_from_local:nullptr;
            motion->segments.push_back(particle_3d_birth_segment(first,last,
                sourced?picture:emitter.group->id,owner,result->origin,a,b,local,kInputMetadataLimit-occupied()-cuts.capacity()*sizeof(double)));
            admit_metadata(static_cast<long double>(force_payload_bytes)+particle_3d_birth_bytes(*motion)+
                result->force_ticks.capacity()*sizeof(Particle3DForceTick)+result->runs.capacity()*sizeof(Particle3DRun));
          }
          const auto& operations=motion->segments.front().operations;
          const bool static_motion=std::all_of(operations.begin(),operations.end(),[](const auto& op){return op.first==op.last;}) &&
              std::all_of(motion->segments.begin(),motion->segments.end(),[&](const auto& part){return part.operations==operations;});
          if(static_motion)motion.reset();else force_payload_bytes+=particle_3d_birth_bytes(*motion);
        }
        Particle3DRun run;
        run.artboard_from_emitter=splat_source?gaussian_splat_world(placement,picture,start).value_or(emitter.placement):
            sourced?spatial_world(placement,picture).value_or(emitter.placement):placement_tracks.empty() ?
            emitter.placement : spatial_world(placement, emitter.group->id).value_or(emitter.placement);
        run.inherit_color=splat_source || (sourced && settings_emitter.inherit_color);
        run.lifetime=settings_emitter.lifetime;
        run.radius=float(settings_emitter.radius);run.speed=settings_emitter.speed;
        run.width=float(settings_emitter.width);run.height=float(settings_emitter.height);run.depth=float(settings_emitter.depth);
        run.emitter=emitter.index;
        run.seed=std::uint32_t(settings_emitter.seed)^emitter.salt;
        run.shape=settings_emitter.emitter_shape;run.emit_from=settings_emitter.emit_from;run.motion=std::move(motion);
        if(flat){run.shape=Particle3DEmitterShape::shape;run.emit_from=birth_source->words[1]==0U?Particle3DEmitFrom::fill:Particle3DEmitFrom::stroke;}
        run.direction=settings_emitter.direction;run.spread=float(settings_emitter.spread*std::numbers::pi/180);
        run.speed_variation=float(settings_emitter.speed_variation);run.lifetime_variation=float(settings_emitter.lifetime_variation);
        run.inherit_velocity=float(settings_emitter.inherit_velocity);run.rotation_variation=float(settings_emitter.rotation_variation);run.source=std::move(birth_source);
        run.tick=std::uint32_t(result->force_ticks.size()-1);run.group=emitter.index+1; // Population (see above).
        const auto births_from_events=events?event_births[emitter.index]:nullptr;
        const bool object_edges=object && !flat && settings_emitter.object_emit==Particle3DObjectEmit::edges;
        auto branching=particle_3d_run_branching(settings_emitter,run,object_edges);
        if(pose || births_from_events || branching) {
          auto& extras=run_extras[emitter.index];
          if(!extras || extras->pose!=pose || extras->events!=births_from_events || extras->branching!=branching) {
            extras=std::make_shared<const Particle3DRunExtras>(Particle3DRunExtras{std::move(pose),births_from_events,branching});
            force_payload_bytes+=sizeof(Particle3DRunExtras);
            admit_metadata(static_cast<long double>(force_payload_bytes)+result->force_ticks.capacity()*sizeof(Particle3DForceTick)+
                result->runs.capacity()*sizeof(Particle3DRun));
          }
          run.extras=extras;
        }
        // Bursts of one step share its birth motion.
        for(std::size_t i=0;i<step_births.size();++i) {
          auto [birth_start,births,spacing]=step_births[i];
          if(i)reserve_input_slot(result->runs,force_payload_bytes+result->force_ticks.capacity()*sizeof(Particle3DForceTick));
          // An Even Burst on a Line or outline births once on every point.
          if(branching && branching->even && branching->points && !events && settings_emitter.emission==Particle3DEmission::burst)
            births=double(branching->points);
          run.start=birth_start;run.interval=spacing;run.increment=birth_increment(births);
          result->runs.push_back(run);
        }
      }
    }
    cursor=next;
    states.push_back({cursor,std::uint32_t(result->runs.size()),tick_maximum,force_payload_bytes-base_payload});
  }
  if(result->force_ticks.size()>retained_count) {
    history->ticks=result->force_ticks;history->runs=result->runs;history->states=std::move(states);
    retain_particle_3d_history(std::move(*history));
  }
  const double boundary=result->completed_ticks?std::as_const(result->force_ticks)[result->completed_ticks-1].end:result->simulation_start;
  const auto boundary_system=relative_system(sampled_placement(0,boundary));
  const auto output_system=relative_system(sampled_placement(0,result->seconds));
  const bool local_space=particle_3d_sample(document,*system,boundary*fps).space==Particle3DSpace::local;
  if(local_space) {
    result->output_from_local=compose(world_origin,output_system);
    result->output_from_world=compose(result->output_from_local,checked_inverse(boundary_system));
    (void)checked_inverse(output_system);
  } else {
    result->output_from_world=world_origin;
    result->output_from_local=compose(world_origin,boundary_system);
  }
  // Interactive motion blur (particles-3d.md 8.5): the artboard shutter, centred on
  // the frame. Keyframed camera-chain and system placement tracks sample at shutter
  // open and close; evaluation-derived camera values hold over the exposure.
  // System Shutter: the artboard angle centred on the frame, or a Custom angle and phase.
  const bool custom=appearance.shutter==Particle3DShutter::custom;
  const double shutter_angle=custom?appearance.shutter_angle:current.timeline(board->id).shutter_angle;
  const double shutter_phase=custom?appearance.shutter_phase:0;
  if(shutter_angle>0 && std::ranges::any_of(result->looks,&Particle3DLook::motion_blur)) {
    result->shutter=shutter_angle/360/fps;result->shutter_offset=shutter_phase/360/fps;
    std::unordered_set<Uuid> camera_chain;
    if(board->output_camera)
      for(auto id=std::optional{*board->output_camera};id;id=current.parent_of(*id))camera_chain.insert(*id);
    std::vector<const AnimationTrack*> camera_tracks;
    for(const auto& track:current.raw_only_animation_tracks())
      if(track.enabled && camera_chain.contains(track.owner))camera_tracks.push_back(&track);
    std::optional<Document> shutter_document;
    for(std::size_t side=0;side<2;++side) {
      const double at=frame+shutter_phase/360+(side?.5:-.5)*shutter_angle/360;
      result->shutter_cameras[side]=*camera;
      if(!camera_tracks.empty()) {
        if(!shutter_document)shutter_document=current;
        samples.clear();changed.clear();
        for(const auto* track:camera_tracks)if(const auto value=sample_track(*track,at)) {
          samples.push_back({track->id,track->owner,track->property,*value});changed.push_back(track->owner);
        }
        apply_animation_samples(*shutter_document,samples,current.mutation_revision(),changed);
        if(const auto moved=output_camera_view(*shutter_document,*board))result->shutter_cameras[side]=*moved;
      }
      result->shutter_output_from_world[side]=result->output_from_world;
      result->shutter_output_from_local[side]=result->output_from_local;
      if(local_space) {
        result->shutter_output_from_local[side]=compose(world_origin,relative_system(sampled_placement(0,at/fps)));
        result->shutter_output_from_world[side]=compose(result->shutter_output_from_local[side],checked_inverse(boundary_system));
      }
    }
  }
  result->trails=particle_3d_trails(current,colors?*colors:current,owner,frame,fps,result->groups,result->force_ticks);
  result->connects=particle_3d_connects(current,colors?*colors:current,owner,frame,result->groups);
  result->kaleidoscopes=particle_3d_kaleidoscopes(current,owner,frame,result->groups);
  if(replay) {
    result->cache=replay;
    result->seconds=replay->cache_frame/fps;
  }
  return result;
} catch(const std::runtime_error& error) {
  throw std::runtime_error("3D particle evaluation at frame "+std::to_string(frame)+": "+error.what());
}
} // namespace vecto::core
