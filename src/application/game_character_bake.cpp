// GAME-040: the export's bake passes (include/vecto/application/game_character_bake.hpp). Every
// pass works on copies inside the export snapshot and uses Vecto's own operations: a retargeted
// clip is played through its Retarget Map by Vecto's composition and recorded at every frame of
// its coverage; animation layers fold into each Action with Merge Down (the layer's frame 0 is the
// Action's first frame, as the runtime check plays an Action from frame 0); Track, Stabilize,
// Landmark and Attach tags are sampled per Action frame with Bake Transforms (prepare_rig_bake).
// Each pass measures what it changes: the largest node position difference from Vecto's own
// evaluation of the unbaked Action.
#include "vecto/application/game_character_bake.hpp"

#include "vecto/application/output.hpp"
#include "vecto/core/animation.hpp"
#include "vecto/core/animation_clips.hpp"
#include "vecto/core/animation_layers.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/frame_document.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/retarget_map.hpp"
#include "vecto/core/rig_bake.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>
#include <stdexcept>

namespace vecto::application {
namespace {
using core::AnimationSource;
using core::AnimationTrack;
using core::Document;
using core::Uuid;
using Status = GameCharacterStatus;
using Subtree = std::unordered_set<std::string>;

const std::array<std::string_view, 5> kTransformChannels{core::kTransformPositionX, core::kTransformPositionY,
                                                         core::kTransformRotation, core::kTransformScaleX,
                                                         core::kTransformScaleY};

// The largest node position difference from Vecto, and where it is.
struct Drift final {
  double largest{};
  std::string action;
  double frame{};
  bool measured{};
  void note(double difference, const std::string& name, double at) {
    if (measured && difference <= largest) return;
    largest = difference;
    action = name;
    frame = at;
    measured = true;
  }
  void note(const Drift& other) {
    if (other.measured) note(other.largest, other.action, other.frame);
  }
};

using Positions = std::vector<core::Point>;

// The world position of every node of the character in an evaluated document.
Positions positions(const Document& evaluated, const GameCharacterPlan& plan) {
  Positions result;
  for (const auto& node : plan.nodes) {
    const auto world = node.kind == GameCharacterNodeKind::external_target ? std::nullopt
                                                                          : evaluated.world_matrix(node.id);
    result.push_back(world ? core::Point{world->tx, world->ty} : core::Point{});
  }
  return result;
}

double difference(const Positions& a, const Positions& b) {
  double largest = 0;
  for (std::size_t i = 0; i < a.size() && i < b.size(); ++i)
    largest = std::max({largest, std::abs(a[i].x - b[i].x), std::abs(a[i].y - b[i].y)});
  return largest;
}

// Vecto's composition of every channel at a frame (clips, layers, retargeting), before the
// constraint pass.
Document sampled(const Document& document, double frame) {
  return core::sampled_document_at_frame(document, frame, document.mutation_revision() + 1, {}).scratch();
}

Subtree subtree_of(const Document& document, const Uuid& root) {
  Subtree result;
  std::vector<Uuid> open{root};
  while (!open.empty()) {
    const auto id = open.back();
    open.pop_back();
    if (!result.insert(id.text()).second) continue;
    if (const auto* children = document.children_of(id)) open.insert(open.end(), children->begin(), children->end());
  }
  return result;
}

bool control_track(const AnimationTrack& track) noexcept {
  return core::animation_layer_control_property(track.property) || core::animation_clip_control_property(track.property);
}

// Removes the timeline keys; the layer and clip controls stay.
void clear_timeline(Document& document) {
  std::erase_if(document.mutable_animation_tracks(), [](const AnimationTrack& track) { return !control_track(track); });
}

// The Action's enabled tracks as timeline keys, its first frame at `origin` (the runtime check's rule).
void play(Document& document, const AnimationSource& action, double origin = 0) {
  auto& tracks = document.mutable_animation_tracks();
  for (auto track : action.tracks) {
    if (!track.enabled) continue;
    track.id = core::make_uuid_v7();
    for (auto& key : track.keys) {
      key.id = core::make_uuid_v7();
      key.frame += origin - action.range_start;
    }
    tracks.push_back(std::move(track));
  }
}

// The timeline tracks of the character's objects, back in the Action's source frames.
std::vector<AnimationTrack> recorded(const Document& document, const Subtree& subtree, const AnimationSource& action) {
  std::vector<AnimationTrack> result;
  for (auto track : document.base_animation_tracks()) {
    if (control_track(track) || !subtree.contains(track.owner.text())) continue;
    for (auto& key : track.keys) key.frame += action.range_start;
    result.push_back(std::move(track));
  }
  return result;
}

std::int64_t last_frame(double duration) { return static_cast<std::int64_t>(std::floor(duration + 1e-9)); }

// --- Retargeted clips ---------------------------------------------------------------------

struct Channel final {
  Uuid owner;
  std::string property;
  std::vector<double> samples;
};

std::optional<double> channel_value(const Document& document, const Uuid& owner, std::string_view property) {
  if (property == "bone.stretch") {
    const auto* group = document.find_group(owner);
    return group && group->bone ? std::optional{group->bone->stretch} : std::nullopt;
  }
  if (std::ranges::find(kTransformChannels, property) == kTransformChannels.end()) {
    // Any other number the clip plays: a pose weight, a control's value, In Front, a Strength.
    const auto value = core::animation_base_value(document, owner, property);
    const auto* number = value ? std::get_if<double>(&*value) : nullptr;
    return number ? std::optional{*number} : std::nullopt;
  }
  const auto* transform = document.transform_of(owner);
  if (!transform) return std::nullopt;
  if (property == core::kTransformPositionX) return transform->position.x;
  if (property == core::kTransformPositionY) return transform->position.y;
  if (property == core::kTransformRotation) return transform->rotation;
  if (property == core::kTransformScaleX) return transform->scale.x;
  return transform->scale.y;
}

struct Retargeted final {
  AnimationSource action;
  std::string problem;
  Drift drift;
};

// The clip alone over the rest pose, recorded at every whole frame of its coverage: what Vecto
// shows through the Retarget Map (root motion, retarget pose and IK hand-over included).
Retargeted retarget_clip(const Document& document, const Uuid& id, const GameCharacterPlan& plan,
                         std::stop_token stop) {
  Retargeted result;
  Document truth = document;
  const auto clip = *truth.find_animation_clip(id);
  const auto* found = document.find_animation_source(clip.source);
  if (!found) {
    result.problem = "The clip's source is missing.";
    return result;
  }
  const auto source = std::make_shared<const AnimationSource>(*found);  // the copy's stores change below
  std::vector<Uuid> others;
  for (const auto& other : truth.animation_clips())
    if (other.id != id) others.push_back(other.id);
  for (const auto& other : others) (void)truth.delete_animation_clip(other);
  std::vector<Uuid> layers;
  for (const auto& layer : truth.animation_layers()) layers.push_back(layer.id);
  for (const auto& layer : layers) (void)truth.delete_animation_layer(layer);
  clear_timeline(truth);
  Document rest = truth;
  (void)rest.delete_animation_clip(id);

  std::vector<Channel> channels;
  for (const auto& node : plan.nodes) {
    if (node.kind == GameCharacterNodeKind::external_target) continue;
    if (std::ranges::none_of(clip.bindings, [&](const auto& binding) { return binding.target == node.id; })) continue;
    for (const auto property : kTransformChannels) channels.push_back({node.id, std::string(property), {}});
    if (node.kind == GameCharacterNodeKind::bone) channels.push_back({node.id, "bone.stretch", {}});
  }
  // The other number channels the played (retargeted) source moves on the character: pose
  // weights, control values, In Front, constraint Strength.
  const auto subtree = subtree_of(document, plan.root);
  if (const auto played = core::animation_clip_played_source(truth, clip)) {
    for (const auto& track : played->tracks) {
      if (!track.enabled || track.value_type != core::AnimationValueType::number) continue;
      auto owner = track.owner;
      if (const auto binding = std::ranges::find(clip.bindings, owner, &core::AnimationClipBinding::slot);
          binding != clip.bindings.end())
        owner = binding->target;
      const bool transform = std::ranges::find(kTransformChannels, track.property) != kTransformChannels.end();
      if (!subtree.contains(owner.text()) || transform || track.property == "bone.stretch")
        continue;
      if (!channel_value(rest, owner, track.property)) continue;
      if (std::ranges::any_of(channels, [&](const Channel& c) { return c.owner == owner && c.property == track.property; }))
        continue;
      channels.push_back({owner, track.property, {}});
    }
  }
  const double length = std::max(0.0, clip.end - clip.start);
  const auto last = last_frame(length - 1e-6);  // the last whole frame inside [start, end)
  for (std::int64_t i = 0; i <= last; ++i) {
    if (stop.stop_requested()) throw std::runtime_error("Export cancelled");
    const auto shown = sampled(truth, clip.start + double(i));
    for (auto& channel : channels)
      channel.samples.push_back(channel_value(shown, channel.owner, channel.property).value_or(0));
  }

  auto& action = result.action;
  action.id = id;
  action.name = source->name;
  action.capture_fps = plan.frame_rate;
  action.range_start = clip.start;
  action.range_end = clip.start + (source->loop ? length : double(std::max<std::int64_t>(last, 0)));
  action.character = plan.root;
  action.loop = source->loop;
  for (auto event : source->events) {
    event.frame = core::animation_clip_scene_time(clip, event.frame);
    if (event.frame < action.range_start - 1e-9 || event.frame > action.range_end + 1e-9) continue;
    event.id = core::make_uuid_v7();
    action.events.push_back(std::move(event));
  }
  for (const auto& channel : channels) {
    const auto rest_value = channel_value(rest, channel.owner, channel.property).value_or(0);
    if (std::ranges::all_of(channel.samples, [&](double v) { return std::abs(v - rest_value) <= 1e-12; })) continue;
    AnimationTrack track{core::make_uuid_v7(), channel.owner, channel.property, core::AnimationValueType::number, true, {}};
    for (std::size_t i = 0; i < channel.samples.size(); ++i)
      track.keys.emplace_back(core::make_uuid_v7(), clip.start + double(i), channel.samples[i],
                              core::AnimationInterpolation::linear);
    action.tracks.push_back(std::move(track));
  }

  // Between the recorded frames the game interpolates; Vecto plays the clip.
  play(rest, action, clip.start);
  for (std::int64_t i = 0; i < last; ++i) {
    if (stop.stop_requested()) throw std::runtime_error("Export cancelled");
    const double at = clip.start + double(i) + 0.5;
    result.drift.note(difference(positions(sampled(truth, at), plan), positions(sampled(rest, at), plan)), action.name,
                      double(i) + 0.5);
  }
  if (!result.drift.measured) result.drift.note(0, action.name, 0);
  return result;
}

// --- Animation layers -----------------------------------------------------------------------

struct Merged final {
  std::vector<AnimationTrack> tracks;
  std::string problem;
  Uuid layer;  // the layer that could not merge
  Drift drift;
};

// The Action played alone with the character's layers over it, then Merge Down until no layer is
// left: the composed result becomes the Action's own keys.
Merged merge_layers(const Document& document, const AnimationSource& action, const std::vector<Uuid>& layers,
                    const Subtree& subtree, const GameCharacterPlan& plan, std::stop_token stop) {
  Merged result;
  Document merged = document;
  std::vector<Uuid> clips;
  for (const auto& clip : merged.animation_clips())
    if (!clip.layer || std::ranges::find(layers, *clip.layer) == layers.end()) clips.push_back(clip.id);
  for (const auto& clip : clips) (void)merged.delete_animation_clip(clip);
  std::vector<Uuid> other_layers;
  for (const auto& layer : merged.animation_layers())
    if (std::ranges::find(layers, layer.id) == layers.end()) other_layers.push_back(layer.id);
  for (const auto& layer : other_layers) (void)merged.delete_animation_layer(layer);
  // Merge Down needs a layer's clips flattened to its keys first.
  std::vector<std::pair<Uuid, Uuid>> layer_clips;
  for (const auto& clip : merged.animation_clips()) layer_clips.emplace_back(clip.id, *clip.layer);
  for (const auto& [clip, layer] : layer_clips)
    if (auto refusal = merged.flatten_animation_clip(clip); !refusal.empty()) {
      result.problem = refusal;
      result.layer = layer;
      return result;
    }
  clear_timeline(merged);
  play(merged, action);

  const auto last = last_frame(action.range_end - action.range_start);
  std::vector<Positions> truth;
  for (std::int64_t half = 0; half <= 2 * last; ++half) truth.push_back(positions(sampled(merged, double(half) / 2), plan));
  while (!merged.animation_layers().empty()) {
    if (stop.stop_requested()) throw std::runtime_error("Export cancelled");
    const auto layer = merged.animation_layers().front().id;
    if (auto refusal = merged.merge_animation_layer_down(layer); !refusal.empty()) {
      result.problem = refusal;
      result.layer = layer;
      return result;
    }
  }
  for (std::int64_t half = 0; half <= 2 * last; ++half)
    result.drift.note(difference(truth[std::size_t(half)], positions(sampled(merged, double(half) / 2), plan)),
                      action.name, double(half) / 2);

  result.tracks = recorded(merged, subtree, action);
  for (const auto& track : action.tracks)
    if (!subtree.contains(track.owner.text())) result.tracks.push_back(track);
  return result;
}

// --- Constraints the runtime does not run ---------------------------------------------------

struct Sampled final {
  std::vector<AnimationTrack> tracks;
  std::string problem;
  Drift drift;
};

bool transform_channel(std::string_view property) noexcept {
  return std::ranges::find(kTransformChannels, property) != kTransformChannels.end();
}

std::vector<Positions> evaluated_positions(OutputSnapshot shot, std::int64_t last, const GameCharacterPlan& plan,
                                           std::stop_token stop) {
  std::vector<Positions> result;
  OutputEvaluation reuse;
  for (std::int64_t frame = 0; frame <= last; ++frame) {
    if (stop.stop_requested()) throw std::runtime_error("Export cancelled");
    shot.frame = frame;
    Document evaluated;
    (void)evaluate_output(shot, stop, {}, &evaluated, core::EvaluationQuality::final, &reuse, &shot);
    result.push_back(positions(evaluated, plan));
  }
  return result;
}

// Bake Transforms over the Action's frames with the Action as the only animation; the tags' owners
// take the sampled keys, the rest of the Action stays.
Sampled sample_constraints(const OutputSnapshot& rest, const OutputSnapshot& rest_off, const Document& document,
                           const AnimationSource& action, const std::vector<Uuid>& tags,
                           const std::set<std::string>& owners, const GameCharacterPlan& plan, std::stop_token stop) {
  Sampled result;
  OutputSnapshot shot = rest;
  play(shot.document, action);
  const auto last = last_frame(action.range_end - action.range_start);
  const auto bake = core::prepare_rig_bake(std::make_shared<const Document>(shot.document), tags,
                                           {0, static_cast<std::int32_t>(last)}, stop);
  if (bake.cancelled) throw std::runtime_error("Export cancelled");
  if (!bake.error.empty() || !bake.candidate) {
    result.problem = "Sampling it into keys failed: " + (bake.error.empty() ? std::string("no result") : bake.error) +
                     ". Exclude it or turn it off.";
    return result;
  }
  for (const auto& track : action.tracks) {
    if (owners.contains(track.owner.text()) && transform_channel(track.property)) continue;
    if (game_character_baked_tag_track(document, track)) continue;
    result.tracks.push_back(track);
  }
  for (auto track : bake.candidate->base_animation_tracks()) {
    if (!owners.contains(track.owner.text()) || !transform_channel(track.property)) continue;
    for (auto& key : track.keys) key.frame += action.range_start;
    result.tracks.push_back(std::move(track));
  }
  AnimationSource baked = action;
  baked.tracks = result.tracks;
  OutputSnapshot replay = rest_off;
  play(replay.document, baked);
  const auto truth = evaluated_positions(shot, last, plan, stop);
  const auto played = evaluated_positions(replay, last, plan, stop);
  for (std::size_t frame = 0; frame < truth.size() && frame < played.size(); ++frame)
    result.drift.note(difference(truth[frame], played[frame]), action.name, double(frame));
  return result;
}

GameCharacterRow* row_of(GameCharacterPlan& plan, const std::string& id) {
  const auto found = std::ranges::find(plan.rows, id, &GameCharacterRow::id);
  return found == plan.rows.end() ? nullptr : &*found;
}

std::string drift_text(const Drift& drift) {
  char number[48];
  std::snprintf(number, sizeof number, "%.2g", drift.largest);
  char frame[32];
  std::snprintf(frame, sizeof frame, "%g", drift.frame);
  return " Largest difference from Vecto: " + std::string(number) + " px (frame " + frame + " of " + drift.action +
         ").";
}

}  // namespace

GameCharacterPlan bake_game_character(GameCharacterSnapshot& snapshot, GameCharacterPlan plan, std::stop_token stop) {
  const auto& document = snapshot.source;
  const auto subtree = subtree_of(document, plan.root);
  const auto excluded = [&](const Uuid& id) { return snapshot.excluded.contains(id.text()); };
  std::map<std::string, Drift> drifts;
  std::map<std::string, std::string> problems;

  // The Actions that export, then the Actions of the retargeted clips.
  std::vector<AnimationSource> actions;
  for (const auto& action : plan.actions)
    if (const auto* source = document.find_animation_source(action.id)) actions.push_back(*source);
  bool baked = false;

  // 1. Retargeted clips become Actions.
  for (const auto& clip : game_character_retargeted_clips(document, subtree)) {
    if (excluded(clip)) continue;
    auto retargeted = retarget_clip(document, clip, plan, stop);
    if (!retargeted.problem.empty()) {
      problems[clip.text()] = std::move(retargeted.problem);
      continue;
    }
    drifts[clip.text()] = retargeted.drift;
    actions.push_back(std::move(retargeted.action));
    baked = true;
  }

  // 2. Animation layers merge into every Action.
  std::vector<Uuid> layers;
  for (const auto& layer : game_character_layers(document, subtree))
    if (!excluded(layer)) layers.push_back(layer);
  if (!layers.empty()) {
    baked = true;
    for (auto& action : actions) {
      auto merged = merge_layers(document, action, layers, subtree, plan, stop);
      if (!merged.problem.empty()) {
        problems[merged.layer.text()] = "Merge Down cannot fold it into " + action.name + ": " + merged.problem;
        break;
      }
      action.tracks = std::move(merged.tracks);
      for (const auto& layer : layers) drifts[layer.text()].note(merged.drift);
    }
  }

  // 3. Track, Stabilize, Landmark and Attach (with their objects' other tags) become keys.
  std::vector<Uuid> tags;
  std::set<std::string> owners;
  std::vector<std::pair<Uuid, std::vector<Uuid>>> off;
  for (const auto& node : plan.nodes) {
    if (node.kind == GameCharacterNodeKind::external_target) continue;
    const auto owned = game_character_baked_tags(document, node.id);
    if (owned.empty()) continue;
    off.emplace_back(node.id, owned);
    for (const auto& tag : owned) {
      const auto* row = row_of(plan, tag.text());
      if (!row || row->excluded || row->status != Status::baked) continue;
      tags.push_back(tag);
      owners.insert(node.id.text());
    }
  }
  if (!off.empty()) {
    baked = true;
    OutputSnapshot rest_off = snapshot.rest;
    for (const auto& [owner, owned] : off) {
      auto stack = rest_off.document.object_constraints.find(owner)->tags;
      for (auto& tag : stack)
        if (std::ranges::find(owned, tag.id) != owned.end()) tag.enabled = false;
      if (!rest_off.document.object_constraints.set(owner, std::move(stack)))
        throw std::runtime_error("The export cannot turn the baked constraints off.");
    }
    if (!tags.empty())
      for (auto& action : actions) {
        auto sampled_tags = sample_constraints(snapshot.rest, rest_off, document, action, tags, owners, plan, stop);
        if (!sampled_tags.problem.empty()) {
          for (const auto& tag : tags) problems[tag.text()] = sampled_tags.problem;
          break;
        }
        action.tracks = std::move(sampled_tags.tracks);
        for (const auto& tag : tags) drifts[tag.text()].note(sampled_tags.drift);
      }
    snapshot.rest = std::move(rest_off);
  }
  if (!baked) return plan;

  snapshot.baked = std::move(actions);
  auto result = plan_game_character(document, plan.root, snapshot.excluded, snapshot.baked);
  for (const auto& [id, problem] : problems)
    if (auto* row = row_of(result, id)) {
      row->status = Status::refused;
      row->reason = problem;
    }
  for (const auto& [id, drift] : drifts) {
    auto* row = row_of(result, id);
    if (!row || !drift.measured || row->status != Status::baked) continue;
    row->drift = drift.largest;
    row->drift_action = drift.action;  // GAME-040: where the baked drift is largest
    row->drift_frame = drift.frame;
    row->reason += drift_text(drift);
  }
  return result;
}

}  // namespace vecto::application
