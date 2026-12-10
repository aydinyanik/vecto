#include "vecto/core/physics_bake.hpp"
#include "vecto/core/physics_evaluation.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/physics_bake_intent.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/point_population.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/frame_document.hpp"
#include "vecto/core/object_constraint_pass.hpp"
#include "../evaluation/physics_constraint_motion.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <map>
#include <numbers>
#include <set>
#include <span>
#include <stdexcept>

namespace vecto::core {
namespace {
constexpr std::array channels{kTransformPositionX, kTransformPositionY, kTransformRotation};
constexpr std::size_t maximum_keys = 900000;
using Clock = std::chrono::steady_clock;
double milliseconds(Clock::time_point start) {
  return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}
struct Rotation { double degrees{}, parity{1}; };
Rotation rotation_chain(const Document& doc, std::optional<Uuid> owner) {
  std::vector<Uuid> ancestors;
  while (owner && !doc.find_artboard(*owner)) {
    ancestors.push_back(*owner); owner = doc.parent_of(*owner);
  }
  Rotation result;
  for (auto it = ancestors.rbegin(); it != ancestors.rend(); ++it) {
    const auto& transform = *doc.transform_of(*it);
    const auto matrix=affine_from(transform);
    double rotation=transform.rotation;
    if (transform.affine) {
      rotation=std::atan2(matrix.b,matrix.a)*180/std::numbers::pi;
      rotation+=360*std::round((transform.rotation-rotation)/360);
    }
    // A solved constraint (only present in a constrained_parent() copy) maps the
    // node's own local transform: local = mapping * own.
    if (const auto* mapping = doc.rig_mapping(*it)) {
      result.degrees += result.parity * std::atan2(mapping->b, mapping->a) * 180 / std::numbers::pi;
      if (mapping->a*mapping->d-mapping->b*mapping->c < 0) result.parity *= -1;
    }
    result.degrees += result.parity * rotation;
    if (matrix.a*matrix.d-matrix.b*matrix.c < 0) result.parity *= -1;
  }
  return result;
}
struct LocalSample { double x{}, y{}, angle{}; };
// The parent's constraint tags stay installed after the bake and replay solves them,
// so keys must be local to the solved parent pose, never to its sampled channels.
// Samples the parent's constraint closure and solves it as solve_motion does.
Document constrained_parent(const Document& doc, std::span<const Uuid> closure, double frame, std::stop_token stop) {
  auto work = sampled_owners_at_frame(doc, frame, closure).scratch();
  EvalContext fields;
  fields.authored = &doc;
  fields.sampled = &work;
  fields.frame = frame;
  std::vector<Uuid> changed;
  (void)solve_object_constraints(work, fields, {}, changed,
                                 {.owners = closure, .final_quality = true, .stop = stop});
  return work;
}
struct Target {
  Uuid owner, board, pose;
  std::optional<Uuid> parent;
  std::vector<Uuid> parent_closure;  // empty: no constraint tag decides the parent's world
  TransformIntent base;
  double initial_angle{};
  Rotation initial_parent;
  std::array<AnimationTrack, 3> tracks;
  LocalSample previous;
  std::optional<std::pair<PhysicsPose, AffineTransform>> midpoint;
};
LocalSample convert(const Target& target, const PhysicsPose& pose,
                    const AffineTransform& parent_inverse, Rotation parent) {
  const auto m = compose(parent_inverse, pose.artboard_matrix);
  if (std::abs(target.base.scale.x) < 1e-12 || std::abs(target.base.scale.y) < 1e-12)
    throw std::runtime_error("Bake requires a nonsingular authored scale");
  const double expected = target.initial_angle + target.initial_parent.parity *
      (pose.rotation_delta_degrees - (parent.degrees - target.initial_parent.degrees));
  double angle = std::atan2(m.b / target.base.scale.x, m.a / target.base.scale.x) * 180 / std::numbers::pi;
  angle += 360 * std::round((expected - angle) / 360);
  TransformIntent represented = target.base;
  represented.affine.reset(); represented.rotation = angle;
  represented.position = {m.tx + m.a * target.base.origin.x + m.c * target.base.origin.y,
                          m.ty + m.b * target.base.origin.x + m.d * target.base.origin.y};
  const auto check = affine_from(represented);
  const double tolerance = 1e-6 * std::max({1.,std::abs(m.a),std::abs(m.b),std::abs(m.c),std::abs(m.d)});
  if (!is_finite(represented.position.x) || !is_finite(represented.position.y) || !is_finite(angle) ||
      std::abs(check.a-m.a)>tolerance || std::abs(check.b-m.b)>tolerance ||
      std::abs(check.c-m.c)>tolerance || std::abs(check.d-m.d)>tolerance)
    throw std::runtime_error("Motion requires changing scale or shear; cannot bake to X/Y/rotation keys");
  return {represented.position.x, represented.position.y, angle};
}
void measure(const Target& target, LocalSample local, const PhysicsPose& pose,
             const AffineTransform& parent, double& position_error, double& angle_error) {
  auto transform = target.base; transform.affine.reset();
  transform.position = {local.x,local.y}; transform.rotation = local.angle;
  const auto m = compose(parent, affine_from(transform));
  position_error = std::max(position_error, std::hypot(m.tx-pose.artboard_matrix.tx,m.ty-pose.artboard_matrix.ty));
  const double angle = std::atan2(m.b,m.a)-std::atan2(pose.artboard_matrix.b,pose.artboard_matrix.a);
  angle_error = std::max(angle_error,std::abs(std::remainder(angle*180/std::numbers::pi,360)));
}
std::size_t clone_bake_count(const Document& document,const Uuid& owner) {
  auto source=document.physics.physics_source_document();const auto* board=source.owning_artboard(owner);
  const auto* world=board?source.physics.physics_world(board->id):nullptr;if(!world)return 0;
  const auto board_id=board->id;
  source=sampled_document_at_frame(source,world->start_frame,0,{}).scratch();
  for(const auto& generator:document.generate_modifiers())if(generator.kind==GenerateModifierKind::cloner) {
    auto value=*source.find_generate_modifier(generator.id);value.cloner_viewport_display=ClonerViewportDisplay::full;
    (void)source.replace_generate_modifier(value.id,value);
  }
  RectangleEvaluator geometry;const auto output=geometry.evaluate(source,board_id);std::set<std::string> paths;
  if(output.scene)for(const auto& item:output.scene->items)for(const auto& occurrence:item.clone_occurrences)
    if(const auto* body=source.physics.rigid_body(occurrence.cloner);body&&body->enabled) {
      if(occurrence.cloner==owner)paths.insert(occurrence.path);
      break;
    }
  return paths.size();
}
}

PhysicsBakePreview preview_physics_bake(const Document& doc, const std::vector<Uuid>& selection,
                                       const PhysicsBakeOptions& options) {
  PhysicsBakePreview result; result.selected = selection.size();
  if (options.first < -1000000000 || options.last > 1000000000 || options.first > options.last) {
    result.error = "Choose an inclusive start/end range within the timeline frame limits"; return result;
  }
  for (const auto& owner : selection) {
    const auto* body = doc.physics.rigid_body(owner);
    if (!body || (!body->enabled && !doc.physics.physics_bake(owner)) || doc.effective_lock(owner,LockScope::full_branch) ||
        doc.effective_lock(owner,LockScope::transform) ||
        std::ranges::find(result.owners,owner)!=result.owners.end()) continue;
    const auto problem = physics_eligibility(doc,owner);
    if(body->collision_shape==CollisionShapeMode::soft_body) {
      result.error="Soft Body deformation cannot be baked to Transform keys";return result;
    }
    if(body->fracture.enabled||doc.find_composed_read_animation_track(owner,kFractureEnabled)) {
      result.error="Breakable fragments cannot be baked to Transform keys";return result;
    }
    if (!problem.empty()) { result.error = std::string(doc.name_of(owner))+": "+problem; return result; }
    const auto* board = doc.owning_artboard(owner);
    const auto* world = board ? doc.physics.physics_world(board->id) : nullptr;
    if (!world || options.first < world->start_frame) {
      result.error = "Bake range must start at or after the world's simulation start"; return result;
    }
    result.owners.push_back(owner);
    const bool clone=doc.find_generate_modifier(owner)!=nullptr;
    const auto count=clone?clone_bake_count(doc,owner):1;
    if(!count){result.error="Selected Cloner has no generated physics bodies";return result;}
    result.keys+=count*3*(std::int64_t(options.last)-options.first+1);
    if(clone)continue;
    if (doc.physics.physics_bake(owner)) continue; // Original conflict choice is retained with the source backup.
    for (auto property : channels) if (const auto* track=doc.find_composed_read_animation_track(owner,property)) {
      result.conflicts.push_back(std::string(doc.name_of(owner))+" / "+std::string(property));
      result.disabled_tracks += !track->enabled;
      result.replaced_keys += std::ranges::count_if(track->keys,[&](const auto& key) {
        return key.frame>=options.first && key.frame<=options.last;
      });
    }
  }
  if (result.owners.empty()) result.error = "Select unlocked objects with enabled Rigid Body tags";
  else if (result.keys>maximum_keys) result.error = "Bake exceeds 900,000 generated keys; shorten the range or selection";
  return result;
}

PhysicsBakeResult prepare_physics_bake(std::shared_ptr<const Document> source,
    const std::vector<Uuid>& selection, const PhysicsBakeOptions& options, std::stop_token stop,
    const std::function<void(std::size_t,std::size_t)>& progress) {
  PhysicsBakeResult result; result.source=std::move(source);
  auto cancelled = [&] { if (!stop.stop_requested()) return false; result.cancelled=true; return true; };
  if (cancelled()) return result;
  if (!result.source) { result.error="Missing bake source"; return result; }
  const auto& live=*result.source;
  const auto preview=preview_physics_bake(live,selection,options);
  if (!preview.error.empty()) { result.error=preview.error; return result; }
  if (!preview.conflicts.empty() && !options.replace_existing) {
    result.error="Existing transform tracks conflict; explicitly choose Replace keys in range"; return result;
  }
#ifndef VECTO_HAS_PHYSICS
  result.error="Physics evaluation is unavailable in this build";
#else
  try {
    const auto start=Clock::now();
    const auto doc=live.physics.physics_source_document();
    CollisionProxyCache proxies; PhysicsSimulation simulation;
    std::map<std::string,PhysicsDefinition> definitions;
    std::map<std::string,FrameDocument> initial_documents;
    std::vector<Target> targets;
    std::map<std::string,PhysicsBakeIntent> clone_bakes;
    for (const auto& owner:preview.owners) {
      if (cancelled()) return result;
      const auto board=doc.owning_artboard(owner)->id;
      if (!definitions.contains(board.text())) {
        std::string warning;
        auto definition=physics_definition(doc,*doc.physics.physics_world(board),warning,&proxies,stop);
        if (cancelled()) return result;
        if (!warning.empty()) throw std::runtime_error(warning);
        definitions.emplace(board.text(),std::move(definition));
        initial_documents.emplace(board.text(),sampled_document_at_frame(doc,doc.physics.physics_world(board)->start_frame,0,{}));
      }
      const Document& initial=initial_documents.at(board.text());
      const bool clone=doc.find_generate_modifier(owner)!=nullptr;
      for(const auto& body:definitions.at(board.text()).bodies) {
      if(clone?body.cloner!=owner:body.intent.owner!=owner)continue;
      Target target; target.owner=owner; target.board=board;target.pose=body.intent.owner;
      target.parent=clone?std::optional{owner}:doc.parent_of(owner);
      if (target.parent)
        if (auto closure=constraint_motion_closure(doc,*target.parent); closure.constrained)
          target.parent_closure=std::move(closure.nodes);
      std::optional<Document> solved_initial;
      if (!target.parent_closure.empty())
        solved_initial=constrained_parent(doc,target.parent_closure,doc.physics.physics_world(board)->start_frame,stop);
      const Document& initial_parent=solved_initial?*solved_initial:initial;
      target.base=*doc.transform_of(owner);
      auto initial_transform=*initial.transform_of(owner);
      if(clone) {
        const auto parent=inverse(*initial_parent.world_matrix(owner));if(!parent)throw std::runtime_error("Singular clone bake frame");
        const auto local=decompose(compose(*parent,compose(affine_from(initial.find_artboard(board)->transform),body.initial)));
        if(!local)throw std::runtime_error("Clone pose cannot be represented by editable transform keys");
        target.base=*local;target.base.affine.reset();initial_transform=target.base;
        auto& bake=clone_bakes[owner.text()];bake.owner=owner;bake.clones.push_back({body.occurrence_path,target.base});
      }
      const auto initial_matrix=affine_from(initial_transform);
      target.initial_angle=std::atan2(initial_matrix.b/target.base.scale.x,initial_matrix.a/target.base.scale.x)*180/std::numbers::pi;
      target.initial_angle+=360*std::round((initial_transform.rotation-target.initial_angle)/360);
      target.initial_parent=rotation_chain(initial_parent,target.parent);
      for (std::size_t i=0;i<3;++i) {
        auto& track=target.tracks[i];
        const auto property=clone?clone_bake_property(body.occurrence_path,channels[i]):std::string(channels[i]);
        if (const auto* existing=(clone?live:doc).find_base_animation_track(owner,property)) track=*existing;
        else { track.id=make_uuid_v7(); track.owner=owner; track.property=property; }
        if (live.physics.physics_bake(owner))
          if (const auto* current=live.find_base_animation_track(owner,property)) track.id=current->id;
        track.enabled=true;
        // Retain old keys until merge, so replaced frame identities survive.
      }
      targets.push_back(std::move(target));
      }
    }
    if(targets.empty())throw std::runtime_error("Selected bodies have no accepted simulated poses");
    if(targets.size()*3*(std::int64_t(options.last)-options.first+1)>maximum_keys)
      throw std::runtime_error("Bake exceeds 900,000 generated keys; shorten the range or selection");
    std::vector<std::array<std::vector<AnimationKey>,3>> generated(targets.size());
    for (auto& tracks:generated) for (auto& keys:tracks) keys.reserve(std::size_t(options.last-options.first)+1);
    auto sampled=doc;
    const std::size_t total=2*std::size_t(options.last-options.first)+1;
    for (std::size_t sample=0;sample<total;++sample) {
      if (cancelled()) return result;
      const double frame=options.first+double(sample)*.5;
      apply_animation_samples(sampled,sample_animation_frame(doc,frame),sample+1,{});
      std::map<std::string,PhysicsPose> poses;
      for (const auto& [board,definition]:definitions) {
        const auto output=simulation.sample(definition,frame,stop);
        if (cancelled() || output.cancelled) { result.cancelled=true; return result; }
        result.metrics.physics_bytes=std::max(result.metrics.physics_bytes,output.retained_bytes+proxies.retained_bytes());
        for (const auto& pose:output.poses) poses.emplace(pose.owner.text(),pose);
      }
      // Solved parents of this sample, shared by bodies under the same parent.
      std::map<std::string,Document> solved_parents;
      for (std::size_t index=0;index<targets.size();++index) {
        if (cancelled()) return result;
        auto& target=targets[index];
        const auto found=poses.find(target.pose.text());
        if (found==poses.end()) throw std::runtime_error("Selected body has no accepted simulated pose");
        const Document* parent_document=&sampled;
        if (!target.parent_closure.empty()) {
          auto solved=solved_parents.find(target.parent->text());
          if (solved==solved_parents.end())
            solved=solved_parents.emplace(target.parent->text(),
                                          constrained_parent(doc,target.parent_closure,frame,stop)).first;
          parent_document=&solved->second;
        }
        const auto board_inverse=inverse(affine_from(doc.find_artboard(target.board)->transform));
        const auto parent_world=target.parent ? parent_document->world_matrix(*target.parent) :
            std::optional{affine_from(doc.find_artboard(target.board)->transform)};
        if (!board_inverse || !parent_world) throw std::runtime_error("Missing bake parent transform");
        const auto parent=compose(*board_inverse,*parent_world);
        const auto parent_inverse=inverse(parent);
        if (!parent_inverse) throw std::runtime_error("Singular animated parent cannot be baked");
        const auto local=convert(target,found->second,*parent_inverse,rotation_chain(*parent_document,target.parent));
        if (sample%2) { target.midpoint=std::pair{found->second,parent}; continue; }
        measure(target,local,found->second,parent,result.metrics.sampled_position_error,result.metrics.sampled_angle_error);
        if (target.midpoint) {
          const LocalSample middle{(target.previous.x+local.x)*.5,(target.previous.y+local.y)*.5,
                                    (target.previous.angle+local.angle)*.5};
          measure(target,middle,target.midpoint->first,target.midpoint->second,
                  result.metrics.midpoint_position_error,result.metrics.midpoint_angle_error);
          target.midpoint.reset();
        }
        target.previous=local;
        const std::array values{local.x,local.y,local.angle};
        for (std::size_t channel=0;channel<3;++channel) {
          const auto& existing=target.tracks[channel].keys;
          const auto at=std::lower_bound(existing.begin(),existing.end(),frame,[](const auto& key,double f){return key.frame<f;});
          auto id=at!=existing.end() && at->frame==frame ? at->id : make_uuid_v7();
          generated[index][channel].push_back({id,std::int32_t(frame),values[channel],AnimationInterpolation::linear});
        }
      }
      if (progress) progress(sample+1,total);
    }
    result.metrics.sampling_ms=milliseconds(start);
    const auto install_start=Clock::now(); std::vector<AnimationTrack> tracks;
    for (std::size_t index=0;index<targets.size();++index) for (std::size_t channel=0;channel<3;++channel) {
      if (cancelled()) return result;
      auto track=std::move(targets[index].tracks[channel]);
      std::erase_if(track.keys,[&](const auto& key){return key.frame>=options.first && key.frame<=options.last;});
      auto& keys=generated[index][channel];
      if (track.keys.empty()) track.keys=std::move(keys);
      else {
        track.keys.insert(track.keys.end(),std::make_move_iterator(keys.begin()),std::make_move_iterator(keys.end()));
        std::vector<AnimationKey>().swap(keys);
      }
      std::ranges::sort(track.keys,{},&AnimationKey::frame);
      result.metrics.key_bytes+=track.keys.capacity()*sizeof(AnimationKey);
      for (const auto& key:track.keys) result.metrics.key_bytes+=key.id.text().capacity();
      tracks.push_back(std::move(track));
    }
    if (cancelled()) return result;
    auto candidate=live;
    std::vector<PhysicsBakeIntent> populations;for(auto& [owner,bake]:clone_bakes)populations.push_back(std::move(bake));
    if (!candidate.physics.install_physics_bake(std::move(tracks),options.first,options.last,stop,std::move(populations)))
      throw std::runtime_error("Generated bake tracks failed document validation");
    if (cancelled()) return result;
    result.metrics.installation_ms=milliseconds(install_start);
    result.candidate=std::move(candidate);
  } catch (const std::exception& error) { if (!cancelled()) result.error=error.what(); }
#endif
  return result;
}
} // namespace vecto::core
