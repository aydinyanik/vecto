#include "vecto/core/rig_bake.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/object_constraint_pass.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
struct Channel final {
  Uuid owner;
  std::string property;
  std::vector<double> samples;
  double tolerance{};
};
// Sampled authored value (keyed or base) of a numeric bone property.
double sampled_number(const Document& doc, const Uuid& owner, std::string_view property, double frame) {
  if (const auto* track = doc.find_composed_read_animation_track(owner, std::string(property)); track && track->enabled)
    if (const auto value = sample_track(*track, frame))
      if (const auto* number = std::get_if<double>(&*value)) return *number;
  const auto base = bone_property_value(doc, owner, property);
  return base ? std::get<double>(*base) : 1.0;
}
void unwrap_degrees(std::vector<double>& values) {
  for (std::size_t i = 1; i < values.size(); ++i)
    values[i] = values[i - 1] + std::remainder(values[i] - values[i - 1], 360.0);
}
}  // namespace

std::vector<std::size_t> reduce_linear_keys(const std::vector<double>& samples, double tolerance) {
  if (samples.size() <= 2) {
    std::vector<std::size_t> all(samples.size());
    for (std::size_t i = 0; i < all.size(); ++i) all[i] = i;
    return all;
  }
  // Iterative Douglas-Peucker over (frame, value) with vertical error.
  std::vector<bool> keep(samples.size());
  keep.front() = keep.back() = true;
  std::vector<std::pair<std::size_t, std::size_t>> stack{{0, samples.size() - 1}};
  while (!stack.empty()) {
    const auto [a, b] = stack.back();
    stack.pop_back();
    double worst = 0;
    std::size_t at = a;
    for (std::size_t i = a + 1; i < b; ++i) {
      const double t = double(i - a) / double(b - a);
      const double error = std::abs(samples[a] + (samples[b] - samples[a]) * t - samples[i]);
      if (error > worst) { worst = error; at = i; }
    }
    if (worst > tolerance) {
      keep[at] = true;
      stack.emplace_back(a, at);
      stack.emplace_back(at, b);
    }
  }
  std::vector<std::size_t> result;
  for (std::size_t i = 0; i < keep.size(); ++i) if (keep[i]) result.push_back(i);
  return result;
}

bool constraint_tag_direct(const Document& doc, const Uuid& owner, const ConstraintTag& tag) {
  const auto keyed = [&](std::string_view member) {
    return doc.find_composed_read_animation_track(owner, constraint_tag_address(tag.id, member)) != nullptr;
  };
  if ((!tag.enabled && !keyed(kConstraintEnabled)) || (tag.strength == 0 && !keyed(kConstraintStrength))) return true;
  // A Poses tag whose weights are all zero and unkeyed changes nothing.
  return tag.kind == ObjectConstraintKind::poses && std::ranges::all_of(tag.poses.poses, [&](const RigPose& pose) {
    return pose.weight == 0 && !doc.find_composed_read_animation_track(owner, rig_pose_weight_address(tag.id, pose.id));
  });
}

RigBakePreview preview_rig_bake(const Document& doc, const std::vector<Uuid>& selection, const RigBakeOptions& options) {
  RigBakePreview result;
  const auto add = [&](const Uuid& tag) {
    if (std::ranges::find(result.tags, tag) == result.tags.end()) result.tags.push_back(tag);
  };
  const auto each_tag = [&](const auto& visit) {
    for (const auto& stack : doc.object_constraints.all())
      for (const auto& tag : stack.tags)
        if (tag.enabled && tag.kind != ObjectConstraintKind::poses) visit(stack.owner, tag);  // poses bake by Apply Pose
  };
  // Selected tags, else tags whose owner or chain references are selected, else every tag.
  each_tag([&](const Uuid&, const ConstraintTag& tag) {
    if (std::ranges::find(selection, tag.id) != selection.end()) add(tag.id);
  });
  if (result.tags.empty())
    each_tag([&](const Uuid& owner, const ConstraintTag& tag) {
      const auto& ik = tag.ik;
      for (const auto& id : selection)
        if (id == owner || (tag.kind == ObjectConstraintKind::ik_chain &&
                            (id == ik.end_target || (!ik.bend_target.empty() && id == ik.bend_target))) ||
            std::ranges::count(constraint_chain_bones(doc, owner, tag), id) > 0)
          add(tag.id);
    });
  if (result.tags.empty()) each_tag([&](const Uuid&, const ConstraintTag& tag) { add(tag.id); });
  // An owner's Transform and Parent tags bake together: the keys carry their combined pose.
  for (std::size_t i = 0; i < result.tags.size(); ++i) {
    const auto owner = *doc.object_constraints.owner_of_tag(result.tags[i]);
    if (!constraint_kind_is_chain(doc.object_constraints.tag(result.tags[i])->kind))
      for (const auto& tag : doc.object_constraints.find(owner)->tags)
        if (tag.enabled && !constraint_kind_is_chain(tag.kind)) add(tag.id);
  }
  if (result.tags.empty()) result.error = "There are no constraints to bake";
  else if (options.last < options.first || options.last - options.first > kRigBakeFrameLimit)
    result.error = "Choose an end frame after the start frame (at most 100000 frames)";
  for (const auto& id : result.tags) {
    if (!result.error.empty()) break;
    const auto owner = *doc.object_constraints.owner_of_tag(id);
    const auto& tag = *doc.object_constraints.tag(id);
    const auto name = [&](std::string problem) {
      return doc.name_of(owner).empty() ? problem : std::string(doc.name_of(owner)) + ": " + problem;
    };
    if (constraint_kind_is_chain(tag.kind)) {
      if (tag.kind == ObjectConstraintKind::ik_chain)
        if (auto problem = rig_chain_problem(doc, owner, id, tag.ik); !problem.empty()) result.error = name(std::move(problem));
      if (result.error.empty() && std::ranges::any_of(result.tags, [&](const Uuid& other) {
                 return other != id && doc.object_constraints.owner_of_tag(other) == owner;
               }))
        result.error = name("bake the Bone's chain and its other constraints separately");
    }
  }
  return result;
}

RigBakeResult prepare_rig_bake(std::shared_ptr<const Document> source, const std::vector<Uuid>& tags,
                               const RigBakeOptions& options, std::stop_token stop,
                               const std::function<void(std::size_t, std::size_t)>& progress) {
  RigBakeResult result;
  result.source = source;
  if (!source || tags.empty() || options.last < options.first || options.last - options.first > kRigBakeFrameLimit) {
    result.error = "Nothing to bake";
    return result;
  }
  const auto& doc = *source;
  // One entry per IK or Spring Chain, and one per other constrained owner (its baked tags in stack order).
  struct Bake final {
    Uuid owner;
    std::vector<Uuid> tags;
    const ConstraintTag* chain{};
    std::size_t channel{};  // first of its channels
    std::vector<Uuid> bones;  // a chain's Bones, root first
    std::vector<Uuid> followers;  // an IK Chain's end-rotation followers (child Bones of its end Bone)
  };
  std::vector<Bake> bakes;
  for (const auto& id : tags) {
    const auto owner = doc.object_constraints.owner_of_tag(id);
    if (!owner) {
      result.error = "A constraint no longer exists";
      return result;
    }
    const auto* tag = doc.object_constraints.tag(id);
    const auto grouped = std::ranges::find_if(bakes, [&](const Bake& bake) { return !bake.chain && bake.owner == *owner; });
    if (constraint_kind_is_chain(tag->kind)) {
      bakes.push_back({*owner, {id}, tag, 0, constraint_chain_bones(doc, *owner, *tag), {}});
      const auto* end = doc.find_group(tag->ik.end_bone);
      if (tag->kind == ObjectConstraintKind::ik_chain && end &&
          (tag->ik.end_follow > 0 || doc.find_composed_read_animation_track(*owner, constraint_tag_address(id, "ik.end_follow"))))
        for (const auto& child : end->children)
          if (const auto* group = doc.find_group(child); group && group->bone) bakes.back().followers.push_back(child);
    }
    else if (grouped != bakes.end()) grouped->tags.push_back(id);
    else bakes.push_back({*owner, {id}, nullptr, 0, {}, {}});
  }
  const auto* board = doc.owning_artboard(bakes.front().owner);
  if (std::ranges::any_of(bakes, [&](const Bake& bake) { return doc.owning_artboard(bake.owner) != board; })) {
    result.error = "Bake the constraints of one artboard at a time";
    return result;
  }
  std::vector<Channel> channels;
  for (auto& bake : bakes) {
    bake.channel = channels.size();
    if (bake.chain) {
      // Every Bone's rotation, then every Bone's stretch.
      for (const auto& bone : bake.bones)
        channels.push_back({bone, std::string(kTransformRotation), {}, kRigBakeRotationTolerance});
      for (const auto& bone : bake.bones) channels.push_back({bone, "bone.stretch", {}, kRigBakeStretchTolerance});
      for (const auto& bone : bake.followers)
        channels.push_back({bone, std::string(kTransformRotation), {}, kRigBakeRotationTolerance});
    } else {
      channels.push_back({bake.owner, std::string(kTransformPositionX), {}, kRigBakePositionTolerance});
      channels.push_back({bake.owner, std::string(kTransformPositionY), {}, kRigBakePositionTolerance});
      channels.push_back({bake.owner, std::string(kTransformRotation), {}, kRigBakeRotationTolerance});
      channels.push_back({bake.owner, std::string(kTransformScaleX), {}, kRigBakeStretchTolerance});
      channels.push_back({bake.owner, std::string(kTransformScaleY), {}, kRigBakeStretchTolerance});
    }
  }
  const auto frames = std::size_t(options.last - options.first + 1);
  for (auto& channel : channels) channel.samples.reserve(frames);
  RectangleEvaluator evaluator;
  for (std::size_t i = 0; i < frames; ++i) {
    if (stop.stop_requested()) { result.cancelled = true; return result; }
    const double frame = options.first + double(i);
    (void)evaluator.evaluate_frame(doc, frame, board ? std::optional{board->id} : std::nullopt);
    const auto failed = [&](const Uuid& owner, std::string_view problem) {
      result.error = std::string(doc.name_of(owner)) + ": " + std::string(problem) + " (frame " +
                     std::to_string(std::int64_t(frame)) + ")";
    };
    for (const auto& bake : bakes) {
      auto* channel = &channels[bake.channel];
      if (bake.chain) {
        const auto* chain = rig_chain_state(evaluator.rig_chains(), bake.tags.front());
        if (!chain || !chain->problem.empty()) {
          if (!chain) result.error = "A chain was not solved";
          else failed(bake.owner, chain->problem);
          return result;
        }
        const auto n = bake.bones.size();
        if (chain->rotations.size() != n || chain->stretches.size() != n) {
          failed(bake.owner, "The chain's Bones changed");
          return result;
        }
        for (std::size_t b = 0; b < n; ++b) {
          channel[b].samples.push_back(chain->rotations[b]);
          channel[n + b].samples.push_back(sampled_number(doc, bake.bones[b], "bone.stretch", frame) * chain->stretches[b]);
        }
        // Followers keep their own rotation on frames where Follow is 0.
        for (std::size_t f = 0; f < bake.followers.size(); ++f) {
          const auto found = std::ranges::find(chain->followers, bake.followers[f]);
          channel[2 * n + f].samples.push_back(
              found != chain->followers.end() ? chain->follower_rotations[std::size_t(found - chain->followers.begin())]
                                              : sampled_number(doc, bake.followers[f], kTransformRotation, frame));
        }
        continue;
      }
      // The owner's own transform that reproduces its constrained world with the tags off:
      // T' = T ∘ (world before the first baked tag)⁻¹ ∘ (world after its last tag).
      const ConstraintTagState *first{}, *last{};
      for (const auto& state : evaluator.object_constraints().tags) {
        if (state.owner != bake.owner) continue;
        if (!first && std::ranges::find(bake.tags, state.tag) != bake.tags.end()) first = &state;
        last = &state;
        if (std::ranges::find(bake.tags, state.tag) != bake.tags.end() && !state.problem.empty()) {
          failed(bake.owner, state.problem);
          return result;
        }
      }
      const auto* sampled = evaluator.frame_document();
      const auto* transform = sampled ? sampled->transform_of(bake.owner) : nullptr;
      const auto incoming = first ? inverse(first->incoming) : std::nullopt;
      const auto local = transform && incoming && last
          ? decompose(compose(compose(affine_from(*transform), *incoming), last->solved), transform->origin) : std::nullopt;
      if (!local) {
        failed(bake.owner, "the constrained pose has no channel form");
        return result;
      }
      channel[0].samples.push_back(local->position.x);
      channel[1].samples.push_back(local->position.y);
      channel[2].samples.push_back(local->rotation);
      channel[3].samples.push_back(local->scale.x);
      channel[4].samples.push_back(local->scale.y);
    }
    ++result.samples;
    if (progress) progress(i + 1, frames);
  }
  Document candidate = doc;
  for (auto& channel : channels) {
    if (channel.property == kTransformRotation) unwrap_degrees(channel.samples);
    const auto* existing = candidate.find_base_animation_track(channel.owner, channel.property);
    const bool constant = std::ranges::all_of(channel.samples, [&](double v) {
      return std::abs(v - channel.samples.front()) <= channel.tolerance;
    });
    // A channel that never moves and has no track needs no keys (stretch usually).
    if (!existing && constant) {
      const auto& t = *candidate.transform_of(channel.owner);
      const double base = channel.property == kTransformPositionX ? t.position.x
                        : channel.property == kTransformPositionY ? t.position.y
                        : channel.property == kTransformRotation  ? t.rotation
                        : channel.property == kTransformScaleX    ? t.scale.x
                        : channel.property == kTransformScaleY    ? t.scale.y
                                                                  : bone_of(candidate, channel.owner)->stretch;
      if (std::abs(base - channel.samples.front()) <= channel.tolerance) continue;
    }
    if (existing) {
      std::vector<TrackKeyRef> replaced;
      for (const auto& key : existing->keys)
        if (key.frame >= options.first && key.frame <= options.last) replaced.push_back({existing->id, key.id});
      if (!replaced.empty() && !candidate.delete_animation_keys(replaced)) {
        result.error = "Existing keys in the range could not be replaced";
        return result;
      }
    }
    AnimationTrack track{make_uuid_v7(), channel.owner, channel.property, AnimationValueType::number, true, {}};
    for (const auto index : reduce_linear_keys(channel.samples, channel.tolerance)) {
      AnimationKey key(make_uuid_v7(), options.first + double(index), channel.samples[index]);
      key.interpolation = AnimationInterpolation::linear;
      track.keys.push_back(std::move(key));
    }
    result.keys += track.keys.size();
    if (!candidate.paste_animation_track(track, {channel.owner, channel.property})) {
      result.error = "Baked keys could not be installed for " + std::string(candidate.name_of(channel.owner));
      return result;
    }
  }
  // The baked keys now carry the pose: disable the tags.
  for (const auto& bake : bakes)
    for (const auto& id : bake.tags) {
      const auto address = constraint_tag_address(id, kConstraintEnabled);
      if (const auto* track = candidate.find_base_animation_track(bake.owner, address))
        if (!candidate.delete_animation_track(track->id)) { result.error = "The Enabled track could not be replaced"; return result; }
      auto stack = candidate.object_constraints.find(bake.owner)->tags;
      std::ranges::find(stack, id, &ConstraintTag::id)->enabled = false;
      if (!candidate.object_constraints.set(bake.owner, std::move(stack))) { result.error = "A constraint could not be disabled"; return result; }
    }
  result.candidate = std::move(candidate);
  return result;
}
}  // namespace vecto::core
