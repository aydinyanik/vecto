// Playback through a Retarget Map (docs/plans/animation-layers-and-clips.md section 10.3).
// The source plays on its own character in a private copy of the document, IK chains solved,
// once per source frame; the solved pose becomes the target's channels as tracks in source
// frames, which then mix, layer, crossfade and flatten like any clip's tracks. Results are
// cached per document, map, source and Root Motion, and kept while no edit touches either
// character (the document's change log), the map, the definitions or the source.
#include "vecto/core/retarget_map.hpp"

#include "retarget_map_internal.hpp"

#include "vecto/core/animation.hpp"
#include "vecto/core/animation_clips.hpp"
#include "vecto/core/animation_layers.hpp"
#include "vecto/core/bone.hpp"
#include "vecto/core/character_definition.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_change_log.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/eval_context.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/object_constraint_pass.hpp"
#include "vecto/core/rig_pose.hpp"

#include <algorithm>
#include <cmath>
#include <list>
#include <mutex>
#include <unordered_map>
#include <unordered_set>

namespace vecto::core {
namespace {

using retarget_detail::kBoneStretch;

// The cache keeps the most recently used results within both bounds.
constexpr std::size_t kCachedRetargets = 64;
constexpr std::size_t kCachedRetargetKeys = 1'000'000;

// True while this thread computes a retarget: the private copy plays no retargeted clips.
thread_local bool computing = false;

struct PartChannel final {
  Uuid part;
  std::string property;
  friend bool operator==(const PartChannel&, const PartChannel&) = default;
};
struct PartChannelHash final {
  std::size_t operator()(const PartChannel& channel) const noexcept {
    return std::hash<Uuid>{}(channel.part) ^ (std::hash<std::string>{}(channel.property) << 1U);
  }
};
using PoseValues = std::unordered_map<PartChannel, double, PartChannelHash>;

PoseValues retarget_pose_values(const Document& document, const CharacterDefinition& definition) {
  PoseValues values;
  for (const auto& value : character_retarget_values(document, definition))
    values[{value.part, value.property}] = value.value;
  return values;
}

double pose_value(const Document& document, const PoseValues& pose, const Uuid& part, std::string_view property) {
  if (const auto found = pose.find({part, std::string(property)}); found != pose.end()) return found->second;
  return character_rest_value(document, part, property).value_or(property.starts_with("transform.scale") ? 1.0 : 0.0);
}

// -1 when the part's parent space is mirrored (a negative scale), so its turns read reversed.
double mirror_sign(const Document& document, const Uuid& part) {
  const auto parent = document.parent_of(part);
  if (!parent) return 1.0;
  const auto world = document.world_matrix(*parent);
  if (!world) return 1.0;
  return world->a * world->d - world->b * world->c < 0.0 ? -1.0 : 1.0;
}

std::string object_name(const Document& document, const Uuid& id) {
  if (const auto* node = document.object_of(id); node && !node->name.empty()) return node->name;
  return "an unnamed part";
}

// One source part's share of a target part's turn.
struct Term final {
  Uuid source;
  double weight{1.0};  // the share, times the source parent's mirror sign
  double pose{};       // the source part's retarget-pose rotation
};

// One target channel and how it follows its source part.
struct Operation final {
  Uuid source;
  Uuid target;
  std::string property;
  enum class Kind : std::uint8_t {
    offset,    // rotation: the sum of `terms` (source turns from their retarget poses), times `gain`
    position,  // the source's move from its retarget pose, through `through` (both parents, ratio)
    factor,    // scale and Stretch: the source's factor of its retarget pose
    raw,       // Absolute root position: the source's own value
    solved,    // IK transfer: the target's own IK solve, filled in per frame
  } kind{Kind::offset};
  double source_pose{};
  double target_pose{};
  double gain{1.0};
  int axis{};             // position: 0 for X, 1 for Y
  double source_other{};  // position: the source's retarget pose on the other axis
  Point through{1.0, 0.0};  // position: this axis' row of the source-move-to-target-move matrix
  std::vector<Term> terms;  // offset
};

Operation operation_of(const Uuid& source, const Uuid& target, std::string_view property, Operation::Kind kind) {
  Operation operation;
  operation.source = source;
  operation.target = target;
  operation.property = std::string(property);
  operation.kind = kind;
  return operation;
}

// The rest-state linear part of a part's parent world matrix (identity without a parent).
AffineTransform parent_linear(const Document& document, const Uuid& part) {
  AffineTransform linear;
  if (const auto parent = document.parent_of(part))
    if (const auto world = document.world_matrix(*parent)) {
      linear.a = world->a;
      linear.b = world->b;
      linear.c = world->c;
      linear.d = world->d;
    }
  return linear;
}

// 2x2 linear maps in AffineTransform's convention: (x, y) -> (a x + c y, b x + d y).
Point apply_linear(const AffineTransform& m, Point v) { return {m.a * v.x + m.c * v.y, m.b * v.x + m.d * v.y}; }
double determinant(const AffineTransform& m) { return m.a * m.d - m.b * m.c; }
std::optional<AffineTransform> inverse_linear(const AffineTransform& m) {
  const double det = determinant(m);
  if (!(std::abs(det) > 1e-12)) return std::nullopt;
  AffineTransform inverse;
  inverse.a = m.d / det;
  inverse.b = -m.b / det;
  inverse.c = -m.c / det;
  inverse.d = m.a / det;
  return inverse;
}
AffineTransform multiply_linear(const AffineTransform& left, const AffineTransform& right) {
  AffineTransform product;
  product.a = left.a * right.a + left.c * right.b;
  product.b = left.b * right.a + left.d * right.b;
  product.c = left.a * right.c + left.c * right.d;
  product.d = left.b * right.c + left.d * right.d;
  return product;
}
AffineTransform linear_of(const std::optional<AffineTransform>& world) {
  AffineTransform linear;
  if (world) {
    linear.a = world->a;
    linear.b = world->b;
    linear.c = world->c;
    linear.d = world->d;
  }
  return linear;
}

// A move in the source part's parent space, to the world, scaled and faced, into the target
// part's parent space: M = T^-1 * ratio * F * S, in rest state. Empty when the target's parent
// has no size.
std::optional<AffineTransform> move_matrix(const Document& document, const Uuid& source, const Uuid& target,
                                           double ratio, double facing) {
  const auto to_inverse = inverse_linear(parent_linear(document, target));
  if (!to_inverse) return std::nullopt;
  auto world = parent_linear(document, source);
  world.a *= ratio * facing;
  world.c *= ratio * facing;
  world.b *= ratio;
  world.d *= ratio;
  return multiply_linear(*to_inverse, world);
}

// The share of source part i's turn in the chain's total turn up to fraction `at`: whole past
// its own start, rising along the part before it (interpolated), none before that.
double turn_share(const std::vector<double>& starts, std::size_t part, double at) {
  if (part == 0) return 1.0;
  const double from = starts[part - 1];
  const double to = starts[part];
  if (!(to - from > 1e-12)) return at >= to ? 1.0 : 0.0;
  return std::clamp((at - from) / (to - from), 0.0, 1.0);
}

// A part's pivot and, for a Bone, its tip (stretch included) in `document`'s current pose.
std::optional<Point> part_pivot(const Document& document, const Uuid& part) {
  const auto world = document.world_matrix(part);
  if (!world) return std::nullopt;
  return transform_point(*world, {});
}
std::optional<Point> part_tip(const Document& document, const Uuid& part) {
  const auto* bone = bone_of(document, part);
  const auto world = document.world_matrix(part);
  if (!bone || !world) return part_pivot(document, part);
  return transform_point(*world, {bone->length * bone->stretch, 0.0});
}

// The chain's joints in the current pose: each part's pivot, then the last part's tip.
std::vector<Point> chain_joints(const Document& document, const std::vector<Uuid>& parts) {
  std::vector<Point> joints;
  joints.reserve(parts.size() + 1);
  for (const auto& part : parts) joints.push_back(part_pivot(document, part).value_or(Point{}));
  if (!parts.empty()) joints.push_back(part_tip(document, parts.back()).value_or(joints.back()));
  return joints;
}

// The point at fraction `at` of a chain whose joints sit at `starts` (rest fractions).
Point point_at(const std::vector<Point>& joints, const std::vector<double>& starts, double at) {
  if (joints.empty()) return {};
  std::size_t segment = 0;
  while (segment + 2 < joints.size() && starts[segment + 1] < at) ++segment;
  const double span = starts[segment + 1] - starts[segment];
  const double t = span > 1e-12 ? std::clamp((at - starts[segment]) / span, 0.0, 1.0) : 1.0;
  const Point& a = joints[segment];
  const Point& b = joints[segment + 1];
  return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t};
}

// Which side of the line from `base` to `end` the chain bulges to (+1, -1), from the joint
// farthest from it among `inner`; 0 when the chain is nearly straight.
double bend_side(Point base, Point end, const std::vector<Point>& inner) {
  const Point line{end.x - base.x, end.y - base.y};
  const double reach = std::hypot(line.x, line.y);
  double best = 0.0;
  for (const auto& joint : inner) {
    const Point v{joint.x - base.x, joint.y - base.y};
    const double length = std::hypot(v.x, v.y);
    if (!(reach > 1e-9) || !(length > 1e-9)) continue;
    const double cross = (line.x * v.y - line.y * v.x) / (reach * length);
    if (std::abs(cross) > std::abs(best)) best = cross;
  }
  // About 1 degree: straighter chains keep the side they had.
  if (std::abs(best) < 0.0175) return 0.0;
  return best > 0.0 ? 1.0 : -1.0;
}

// IK transfer of one target IK Chain: the source chain's point at the IK end's fraction, seen
// from the point at the IK root's fraction in the chain root's parent space, moves the End
// Target; the target's own IK then solves.
struct IkDrive final {
  Uuid tag;
  Uuid owner;
  Uuid end_target;
  std::vector<Uuid> bones;                // root first
  std::vector<std::size_t> rotation_ops;  // per bone
  std::vector<std::size_t> stretch_ops;   // per bone; npos when the bone's stretch is not carried
  std::vector<Uuid> source_parts;
  std::vector<double> source_starts;
  double from{};  // fractions of the target chain's length the IK Chain covers
  double to{};
  double source_from{};  // the source chain's matching span: its own IK Chain, else the same fractions
  double source_to{};
  Uuid source_space;  // the chain roots' parents (empty: the artboard)
  Uuid target_space;
  AffineTransform mapping;  // source chain root space -> target chain root space, ratio and facing
  bool flip{};              // the Flip Bend the last frame solved with
};

struct Computed final {
  std::shared_ptr<const AnimationSource> played;
  std::string refusal;
};

Computed compute(const Document& document, const RetargetMap& map, const AnimationSource& source, RootMotion motion) {
  const auto report = retarget_map_report(document, map, &source);
  if (!report.refusal.empty()) return {nullptr, report.refusal};
  const auto& from = *document.characters.find(map.source);
  const auto& to = *document.characters.find(map.target);
  const double first = std::floor(source.range_start);
  const double last = std::ceil(source.range_end);
  if (!(last - first <= kMaximumRetargetFrames))
    return {nullptr, "Retargeting is limited to " + std::to_string(static_cast<int>(kMaximumRetargetFrames)) +
                         " source frames."};
  std::vector<double> frames;
  for (double frame = first; frame <= last; frame += 1.0) frames.push_back(frame);
  for (const double edge : {source.range_start, source.range_end})
    if (std::ranges::find(frames, edge) == frames.end()) frames.push_back(edge);
  std::ranges::sort(frames);

  std::unordered_set<PartChannel, PartChannelHash> keyed;
  for (const auto& track : source.tracks)
    if (track.enabled && !track.keys.empty()) keyed.insert({track.owner, track.property});
  const auto source_pose = retarget_pose_values(document, from);
  const auto target_pose = retarget_pose_values(document, to);
  const double facing = map.facing == RetargetFacing::opposite ? -1.0 : 1.0;

  std::vector<Operation> operations;
  std::unordered_set<PartChannel, PartChannelHash> planned;
  const auto add = [&](Operation operation) -> std::string {
    if (!planned.insert({operation.target, operation.property}).second) return {};
    operation.source_pose = pose_value(document, source_pose, operation.source, operation.property);
    operation.target_pose = pose_value(document, target_pose, operation.target, operation.property);
    if (operation.kind == Operation::Kind::factor && std::abs(operation.source_pose) < 1e-12)
      return "The retarget pose of " + object_name(document, operation.source) +
             " has a scale of 0, so its scale cannot carry over.";
    for (auto& term : operation.terms)
      term.pose = pose_value(document, source_pose, term.source, kTransformRotation);
    operations.push_back(std::move(operation));
    return {};
  };
  const auto operation_index = [&](const Uuid& target, std::string_view property) {
    for (std::size_t index = 0; index < operations.size(); ++index)
      if (operations[index].target == target && operations[index].property == property) return index;
    return std::string::npos;
  };
  const auto has = [&](const Uuid& part, std::string_view property) {
    const auto properties = character_pose_properties(document, part);
    return std::ranges::find(properties, property) != properties.end();
  };
  // `terms` empty: the target part turns with `part` alone. `scale` empty: no position channels.
  const auto link = [&](const Uuid& part, const Uuid& target, bool root, std::optional<double> scale,
                        std::vector<Term> terms) -> std::string {
    const double sign = mirror_sign(document, target) * facing;
    if (terms.empty()) terms.push_back({part, mirror_sign(document, part)});
    auto turn = operation_of(part, target, kTransformRotation, Operation::Kind::offset);
    turn.gain = sign;
    turn.terms = std::move(terms);
    if (auto refusal = add(std::move(turn)); !refusal.empty()) return refusal;
    const bool moves = keyed.contains({part, std::string(kTransformPositionX)}) ||
                       keyed.contains({part, std::string(kTransformPositionY)});
    if (scale && moves && has(target, kTransformPositionX)) {
      const auto through = move_matrix(document, part, target, *scale, facing);
      if (!through) return object_name(document, target) + "'s parent has no size.";
      const Point rows[2] = {{through->a, through->c}, {through->b, through->d}};
      for (int axis = 0; axis < 2; ++axis) {
        const auto property = axis == 0 ? kTransformPositionX : kTransformPositionY;
        const auto other = axis == 0 ? kTransformPositionY : kTransformPositionX;
        auto operation = operation_of(part, target, property, Operation::Kind::position);
        operation.axis = axis;
        operation.source_other = pose_value(document, source_pose, part, other);
        operation.through = rows[axis];
        // Absolute plays the source's own root position, as a clip on the same character would.
        if (root && motion == RootMotion::absolute) operation.kind = Operation::Kind::raw;
        if (auto refusal = add(std::move(operation)); !refusal.empty()) return refusal;
      }
    }
    for (const auto property : {kTransformScaleX, kTransformScaleY, kBoneStretch}) {
      if (!keyed.contains({part, std::string(property)}) || !has(target, property)) continue;
      if (auto refusal = add(operation_of(part, target, property, Operation::Kind::factor)); !refusal.empty())
        return refusal;
    }
    return {};
  };
  if (auto refusal = link(report.source_root, report.target_root, true, report.size_ratio, {}); !refusal.empty())
    return {nullptr, refusal};

  const auto target_ik = retarget_detail::character_ik_chains(document, retarget_detail::character_objects(document, map.target));
  const auto source_ik_chains =
      retarget_detail::character_ik_chains(document, retarget_detail::character_objects(document, map.source));
  std::vector<IkDrive> drives;
  for (const auto& pair : report.pairs) {
    if (pair.pair.transfer == RetargetTransfer::off) continue;
    const auto& source_chain = *retarget_detail::chain_in(from, pair.pair.source_chain);
    const auto& target_chain = *retarget_detail::chain_in(to, pair.pair.target_chain);
    if (source_chain.parts.empty() || target_chain.parts.empty()) continue;
    // Chain ratio for Scaled translation; the characters' size ratio when a chain has no length.
    const double chain_ratio = pair.ratio > 0.0 ? pair.ratio : report.size_ratio;
    std::optional<double> scale;
    if (pair.pair.translation == RetargetTranslation::scaled) scale = chain_ratio;
    if (pair.pair.translation == RetargetTranslation::absolute) scale = 1.0;
    const auto source_starts = retarget_detail::chain_fractions(retarget_detail::artboard_part_lengths(document, source_chain));
    const auto target_starts = retarget_detail::chain_fractions(retarget_detail::artboard_part_lengths(document, target_chain));

    // IK transfer: the target's IK Chain bones take its solve; the End Target follows the source.
    if (pair.pair.transfer == RetargetTransfer::ik) {
      for (const auto& tag : pair.driven_ik_tags) {
        const auto chain = std::ranges::find(target_ik, tag, &retarget_detail::CharacterIkChain::tag);
        if (chain == target_ik.end() || chain->bones.empty()) continue;
        const auto first_bone = std::ranges::find(target_chain.parts, chain->bones.front());
        const auto last_bone = std::ranges::find(target_chain.parts, chain->bones.back());
        if (first_bone == target_chain.parts.end() || last_bone == target_chain.parts.end()) continue;
        IkDrive drive;
        drive.tag = tag;
        drive.owner = chain->owner;
        drive.end_target = chain->end_target;
        drive.bones = chain->bones;
        drive.source_parts = source_chain.parts;
        drive.source_starts = source_starts;
        drive.from = target_starts[static_cast<std::size_t>(first_bone - target_chain.parts.begin())];
        drive.to = target_starts[static_cast<std::size_t>(last_bone - target_chain.parts.begin()) + 1];
        const auto own = pair.driven_ik_tags.size() == 1
                             ? retarget_detail::own_ik_span(source_chain, source_starts, source_ik_chains)
                             : std::nullopt;
        drive.source_from = own ? own->from : drive.from;
        drive.source_to = own ? own->to : drive.to;
        drive.source_space = document.parent_of(source_chain.parts.front()).value_or(Uuid{});
        drive.target_space = document.parent_of(target_chain.parts.front()).value_or(Uuid{});
        const auto mapping = move_matrix(document, source_chain.parts.front(), target_chain.parts.front(), pair.ratio, facing);
        if (!mapping) return {nullptr, object_name(document, target_chain.parts.front()) + "'s parent has no size."};
        drive.mapping = *mapping;
        const auto* settings = document.object_constraints.find(chain->owner);
        const ConstraintTag* found = nullptr;
        if (settings)
          for (const auto& entry : settings->tags)
            if (entry.id == tag) found = &entry;
        drive.flip = found && found->ik.flip_bend;
        const bool stretches = found && found->ik.stretch;
        for (const auto& bone : drive.bones) {
          (void)add(operation_of(bone, bone, kTransformRotation, Operation::Kind::solved));
          drive.rotation_ops.push_back(operation_index(bone, kTransformRotation));
          if (stretches && has(bone, kBoneStretch)) {
            (void)add(operation_of(bone, bone, kBoneStretch, Operation::Kind::solved));
            drive.stretch_ops.push_back(operation_index(bone, kBoneStretch));
          } else {
            drive.stretch_ops.push_back(std::string::npos);
          }
        }
        drives.push_back(std::move(drive));
      }
    }

    for (std::size_t index = 0; index < pair.parts.size(); ++index) {
      const auto& part = pair.parts[index];
      std::vector<Term> terms;
      if (pair.by_fraction) {
        // The chain's turn up to this part's start, less the turn up to the previous part's.
        const double at = target_starts[index];
        const double before = index == 0 ? -1.0 : target_starts[index - 1];
        for (std::size_t i = 0; i < source_chain.parts.size(); ++i) {
          const double share = turn_share(source_starts, i, at) - (index == 0 ? 0.0 : turn_share(source_starts, i, before));
          if (std::abs(share) > 1e-9)
            terms.push_back({source_chain.parts[i], share * mirror_sign(document, source_chain.parts[i])});
        }
        if (terms.empty()) terms.push_back({part.source, 0.0});
      }
      if (auto refusal = link(part.source, part.target, false, scale, std::move(terms)); !refusal.empty())
        return {nullptr, refusal};
    }
  }

  // The source on its own character: the authored rig with the source's values at each frame.
  Document scratch = document;
  const auto source_objects = retarget_detail::character_objects(document, map.source);
  const auto source_ik = retarget_detail::character_ik_chains(document, source_objects);
  std::vector<Uuid> owners;
  for (const auto& chain : source_ik) owners.push_back(chain.owner);
  std::vector<Uuid> moved;
  for (const auto& track : source.tracks)
    if (std::ranges::find(moved, track.owner) == moved.end()) moved.push_back(track.owner);
  std::vector<Uuid> track_ids;
  track_ids.reserve(operations.size());
  for (const auto& operation : operations)
    track_ids.push_back(derived_channel_id(operation.target, map.id.text() + '\n' + operation.property));

  std::vector<std::vector<double>> values(operations.size());
  for (auto& column : values) column.reserve(frames.size());
  std::uint64_t revision = document.mutation_revision() + 1;
  ObjectConstraintResult solved;
  ObjectConstraintResult target_solved;
  // Writes values into the scratch copy (for measuring a pose), returning what they replaced.
  const auto write = [&](const std::vector<std::pair<PartChannel, AnimationValue>>& changes) {
    std::vector<AnimationSample> samples;
    std::vector<AnimationSample> undo;
    std::vector<Uuid> changed;
    for (const auto& [channel, value] : changes) {
      const auto id = derived_channel_id(channel.part, "retarget measure\n" + channel.property);
      if (auto old = animation_base_value(scratch, channel.part, channel.property))
        undo.push_back({id, channel.part, channel.property, std::move(*old)});
      samples.push_back({id, channel.part, channel.property, value});
      if (std::ranges::find(changed, channel.part) == changed.end()) changed.push_back(channel.part);
    }
    apply_animation_samples(scratch, samples, revision++, changed);
    return std::pair{std::move(undo), std::move(changed)};
  };
  const auto restore = [&](const std::pair<std::vector<AnimationSample>, std::vector<Uuid>>& undo) {
    apply_animation_samples(scratch, undo.first, revision++, undo.second);
  };
  for (const double frame : frames) {
    std::vector<AnimationSample> samples;
    samples.reserve(source.tracks.size());
    for (const auto& track : source.tracks) {
      if (!track.enabled || track.keys.empty()) continue;
      auto value = sample_track(track, frame, animation_sampling_rules(track.property));
      if (!value) continue;
      samples.push_back({track.id, track.owner, track.property, std::move(*value)});
    }
    apply_animation_samples(scratch, samples, revision++, moved);
    EvalContext fields;
    fields.authored = &document;
    fields.sampled = &scratch;
    fields.frame = frame;
    PoseValues solved_values;
    if (!owners.empty()) {
      std::vector<Uuid> changed;
      solved = solve_object_constraints(scratch, fields, solved, changed, {.owners = owners});
      for (const auto& chain : solved.chains) {
        if (!chain.problem.empty() || chain.rotations.size() != chain.bones.size()) continue;
        for (std::size_t i = 0; i < chain.bones.size(); ++i) {
          solved_values[{chain.bones[i], std::string(kTransformRotation)}] = chain.rotations[i];
          if (i < chain.stretches.size()) solved_values[{chain.bones[i], std::string(kBoneStretch)}] = chain.stretches[i];
        }
        for (std::size_t i = 0; i < chain.followers.size() && i < chain.follower_rotations.size(); ++i)
          solved_values[{chain.followers[i], std::string(kTransformRotation)}] = chain.follower_rotations[i];
      }
    }
    // The source part's solved value: IK results over its own (keyed or authored) value.
    const auto solved_value = [&](const Uuid& part, std::string_view property, double fallback) {
      const auto base = animation_base_value(scratch, part, property);
      const auto* number = base ? std::get_if<double>(&*base) : nullptr;
      double value = number ? *number : fallback;
      if (const auto found = solved_values.find({part, std::string(property)}); found != solved_values.end())
        value = property == kBoneStretch ? value * found->second : found->second;
      return value;
    };
    for (std::size_t index = 0; index < operations.size(); ++index) {
      const auto& operation = operations[index];
      const double value = solved_value(operation.source, operation.property, operation.source_pose);
      double result = value;
      switch (operation.kind) {
        case Operation::Kind::offset: {
          double turn = 0.0;
          for (const auto& term : operation.terms)
            turn += term.weight * (solved_value(term.source, kTransformRotation, term.pose) - term.pose);
          result = operation.target_pose + operation.gain * turn;
          break;
        }
        case Operation::Kind::position: {
          const auto other = operation.axis == 0 ? kTransformPositionY : kTransformPositionX;
          const double move = value - operation.source_pose;
          const double other_move = solved_value(operation.source, other, operation.source_other) - operation.source_other;
          const double dx = operation.axis == 0 ? move : other_move;
          const double dy = operation.axis == 0 ? other_move : move;
          result = operation.target_pose + operation.through.x * dx + operation.through.y * dy;
          break;
        }
        case Operation::Kind::factor:
          result = operation.target_pose * value / operation.source_pose;
          break;
        case Operation::Kind::raw:
          break;
        case Operation::Kind::solved:
          result = operation.target_pose;  // replaced by the IK solve below
          break;
      }
      values[index].push_back(result);
    }
    if (drives.empty()) continue;

    // IK transfer. The copy already shows the source's solved pose (the solve maps its Bones);
    // the target's retargeted pose goes in, the End Targets move, the target's own IK solves,
    // and its rotations become the channels.
    std::vector<AnimationSample> target_samples;
    std::vector<Uuid> target_owners;
    for (std::size_t index = 0; index < operations.size(); ++index) {
      if (operations[index].kind == Operation::Kind::solved) continue;
      target_samples.push_back({track_ids[index], operations[index].target, operations[index].property,
                                values[index].back()});
      if (std::ranges::find(target_owners, operations[index].target) == target_owners.end())
        target_owners.push_back(operations[index].target);
    }
    apply_animation_samples(scratch, target_samples, revision++, target_owners);
    struct Goal final {
      double side{};       // the bend side the target should solve to, in world terms
      Point base;          // the target IK Chain root's pivot
    };
    std::vector<Goal> goals(drives.size());
    std::vector<std::pair<PartChannel, AnimationValue>> goal_moves;
    for (std::size_t at = 0; at < drives.size(); ++at) {
      auto& drive = drives[at];
      const auto joints = chain_joints(scratch, drive.source_parts);
      const Point start = point_at(joints, drive.source_starts, drive.source_from);
      const Point end = point_at(joints, drive.source_starts, drive.source_to);
      std::vector<Point> inner;
      for (std::size_t i = 1; i + 1 < joints.size(); ++i)
        if (drive.source_starts[i] > drive.source_from + 1e-9 && drive.source_starts[i] < drive.source_to - 1e-9)
          inner.push_back(joints[i]);
      const auto source_space = linear_of(drive.source_space.empty() ? std::nullopt : scratch.world_matrix(drive.source_space));
      const auto target_space = linear_of(drive.target_space.empty() ? std::nullopt : scratch.world_matrix(drive.target_space));
      const auto source_inverse = inverse_linear(source_space);
      if (!source_inverse) continue;
      // The source chain end in its chain root's space, mapped to the target's.
      const Point reach = apply_linear(drive.mapping, apply_linear(*source_inverse, {end.x - start.x, end.y - start.y}));
      const Point world_reach = apply_linear(target_space, reach);
      const Point base = part_pivot(scratch, drive.bones.front()).value_or(Point{});
      const Point goal{base.x + world_reach.x, base.y + world_reach.y};
      // The world map's handedness turns the source's bend side into the target's.
      const double handed = determinant(multiply_linear(target_space, multiply_linear(drive.mapping, *source_inverse)));
      goals[at] = {bend_side(start, end, inner) * (handed < 0.0 ? -1.0 : 1.0), base};
      // Move the End Target so its point lands on the goal.
      const auto* transform = scratch.transform_of(drive.end_target);
      const auto end_world = scratch.world_matrix(drive.end_target);
      if (!transform || !end_world) continue;
      const Point now = transform_point(*end_world, transform->origin);
      const auto parent = scratch.parent_of(drive.end_target);
      const auto parent_inverse = inverse_linear(linear_of(parent ? scratch.world_matrix(*parent) : std::nullopt));
      if (!parent_inverse) continue;
      const Point local = apply_linear(*parent_inverse, {goal.x - now.x, goal.y - now.y});
      goal_moves.push_back({{drive.end_target, std::string(kTransformPositionX)}, transform->position.x + local.x});
      goal_moves.push_back({{drive.end_target, std::string(kTransformPositionY)}, transform->position.y + local.y});
    }
    const auto goal_undo = write(goal_moves);
    std::vector<Uuid> ik_owners;
    for (const auto& drive : drives)
      if (std::ranges::find(ik_owners, drive.owner) == ik_owners.end()) ik_owners.push_back(drive.owner);
    // Flip Bend is set on the private copy's tags (rig setup, not a sampled channel).
    const auto solve_targets = [&] {
      for (const auto& drive : drives)
        if (auto* tag = scratch.object_constraints.mutable_tag(drive.tag)) tag->ik.flip_bend = drive.flip;
      std::vector<Uuid> changed;
      target_solved = solve_object_constraints(scratch, fields, target_solved, changed, {.owners = ik_owners});
    };
    const auto result_of = [&](const IkDrive& drive) -> const RigChainResult* {
      for (const auto& chain : target_solved.chains)
        if (chain.tag == drive.tag && chain.problem.empty() && chain.rotations.size() == drive.bones.size()) return &chain;
      return nullptr;
    };
    solve_targets();
    // Flip Bend where the target bulges to the other side than the source.
    bool flipped = false;
    for (std::size_t at = 0; at < drives.size(); ++at) {
      auto& drive = drives[at];
      const auto* chain = result_of(drive);
      if (!chain || goals[at].side == 0.0) continue;
      // The solve maps the target's Bones too, so the copy shows its solved pose.
      const auto joints = chain_joints(scratch, drive.bones);
      const std::vector<Point> inner(joints.begin() + 1, joints.end() - 1);
      const double side = bend_side(goals[at].base, joints.back(), inner);
      if (side != 0.0 && side != goals[at].side) {
        drive.flip = !drive.flip;
        flipped = true;
      }
    }
    if (flipped) solve_targets();
    for (const auto& drive : drives) {
      const auto* chain = result_of(drive);
      for (std::size_t i = 0; i < drive.bones.size(); ++i) {
        const auto rotation = drive.rotation_ops[i];
        if (rotation != std::string::npos && chain) values[rotation].back() = chain->rotations[i];
        const auto stretch = drive.stretch_ops[i];
        if (stretch == std::string::npos) continue;
        const auto base = animation_base_value(scratch, drive.bones[i], kBoneStretch);
        const auto* number = base ? std::get_if<double>(&*base) : nullptr;
        const double manual = number ? *number : 1.0;
        values[stretch].back() = chain && i < chain->stretches.size() ? manual * chain->stretches[i] : manual;
      }
    }
    restore(goal_undo);
  }

  auto played = std::make_shared<AnimationSource>();
  played->id = source.id;
  played->name = source.name;
  played->capture_fps = source.capture_fps;
  played->range_start = source.range_start;
  played->range_end = source.range_end;
  for (std::size_t index = 0; index < operations.size(); ++index) {
    const auto& operation = operations[index];
    AnimationTrack track;
    track.id = track_ids[index];
    track.owner = operation.target;
    track.property = operation.property;
    track.keys.reserve(frames.size());
    for (std::size_t at = 0; at < frames.size(); ++at)
      track.keys.emplace_back(Uuid{}, frames[at], values[index][at], AnimationInterpolation::linear);
    played->tracks.push_back(std::move(track));
  }
  // The target's IK Chains under Rotation and IK transfer: Strength 0 while the clip plays (it
  // carries the solved pose), faded by Blend In and Out like any channel the clip holds.
  for (const auto& pair : report.pairs)
    for (const auto& tag : pair.held_ik_tags) {
      const auto owner = document.object_constraints.owner_of_tag(tag);
      if (!owner) continue;
      AnimationTrack track;
      track.property = constraint_tag_address(tag, kConstraintStrength);
      track.id = derived_channel_id(*owner, map.id.text() + '\n' + track.property);
      track.owner = *owner;
      track.keys.emplace_back(Uuid{}, frames.front(), 0.0, AnimationInterpolation::linear);
      if (frames.size() > 1) track.keys.emplace_back(Uuid{}, frames.back(), 0.0, AnimationInterpolation::linear);
      played->tracks.push_back(std::move(track));
    }
  return {std::move(played), {}};
}

struct Entry final {
  Uuid document;
  RootMotion motion{};
  RetargetMap map;
  AnimationSource source;
  // Where `source` was read from, compared but never read: an unchanged clip library keeps it.
  const AnimationSource* source_identity{};
  CharacterDefinition from;
  CharacterDefinition to;
  std::unordered_set<Uuid> scope;
  std::uint64_t revision{};
  std::vector<Uuid> last_changed;
  Computed result;
};

class RetargetCache final {
 public:
  // Without `compute`, only a fresh cached result (or nothing).
  Computed get(const Document& document, const RetargetMap& map, const AnimationSource& source, RootMotion motion,
               bool compute_missing) {
    const std::lock_guard lock(mutex_);
    const auto* from = document.characters.find(map.source);
    const auto* to = document.characters.find(map.target);
    // A document and its preview copy can both be fresh for one map; each keeps its entry.
    const Entry* latest = nullptr;
    for (auto it = entries_.begin(); it != entries_.end(); ++it) {
      if (it->document != document.id() || it->map.id != map.id || it->source.id != source.id || it->motion != motion)
        continue;
      if (fresh(*it, document, map, source, from, to)) {
        entries_.splice(entries_.begin(), entries_, it);
        return entries_.front().result;
      }
      if (!latest) latest = &*it;
    }
    // Time-dependency scans only need which channels and keys exist, which an older result holds.
    if (!compute_missing) return latest ? latest->result : Computed{};
    Entry entry;
    entry.document = document.id();
    entry.motion = motion;
    entry.map = map;
    entry.source = source;
    entry.source_identity = &source;
    if (from) entry.from = *from;
    if (to) entry.to = *to;
    for (const auto& owner : {map.source, map.target})
      for (const auto& object : retarget_detail::character_objects(document, owner)) entry.scope.insert(object);
    entry.revision = document.mutation_revision();
    entry.last_changed = document.last_changed_nodes();
    computing = true;
    try {
      entry.result = compute(document, map, source, motion);
    } catch (...) {
      computing = false;
      throw;
    }
    computing = false;
    entries_.push_front(std::move(entry));
    std::size_t keys = 0;
    std::size_t kept = 0;
    for (auto it = entries_.begin(); it != entries_.end();) {
      std::size_t own = 0;
      if (it->result.played)
        for (const auto& track : it->result.played->tracks) own += track.keys.size();
      const bool fits = it == entries_.begin() || (kept < kCachedRetargets && keys + own <= kCachedRetargetKeys);
      if (!fits) {
        it = entries_.erase(it);
        continue;
      }
      keys += own;
      ++kept;
      ++it;
    }
    return entries_.front().result;
  }

 private:
  static bool fresh(Entry& entry, const Document& document, const RetargetMap& map, const AnimationSource& source,
                    const CharacterDefinition* from, const CharacterDefinition* to) {
    // Preview copies keep the document's ID and revision, so the map, both definitions and the
    // source are compared even then; the source by identity first, its keys only when it moved.
    if (!from || !to || entry.map != map || entry.from != *from || entry.to != *to) return false;
    if (entry.source_identity != &source) {
      if (entry.source != source) return false;
      entry.source_identity = &source;
    }
    // A preview copy's own edit takes the revision the document's next edit will take; the
    // nodes that edit changed tell the two apart.
    const auto revision = document.mutation_revision();
    if (revision == entry.revision) return document.last_changed_nodes() == entry.last_changed;
    if (revision < entry.revision) return false;
    const auto changes = document.changes_since(entry.revision);
    if (!changes || changes->unattributed) return false;
    if (std::ranges::any_of(changes->nodes, [&](const Uuid& node) { return entry.scope.contains(node); })) return false;
    entry.revision = revision;
    entry.last_changed = document.last_changed_nodes();
    return true;
  }

  std::mutex mutex_;
  std::list<Entry> entries_;
};

RetargetCache& retarget_cache() {
  static RetargetCache cache;
  return cache;
}

}  // namespace

RootMotion animation_clip_root_motion(const Document& document, const AnimationClip& clip) {
  if (clip.root_motion) return *clip.root_motion;
  if (clip.retarget_map)
    if (const auto* map = find_retarget_map(document, *clip.retarget_map)) return map->root_motion;
  return RootMotion::absolute;
}

Uuid animation_clip_root_part(const Document& document, const AnimationClip& clip) {
  if (!clip.retarget_map) {
    // A defined character travels by its Root part; any other lane by its root object.
    const auto* definition = document.characters.find(clip.root);
    return definition ? retarget_detail::root_part(*definition) : clip.root;
  }
  const auto* map = find_retarget_map(document, *clip.retarget_map);
  const auto* target = map ? document.characters.find(map->target) : nullptr;
  return target ? retarget_detail::root_part(*target) : Uuid{};
}

std::shared_ptr<const AnimationSource> animation_clip_played_source(const Document& document,
                                                                    const AnimationClip& clip, std::string* refusal,
                                                                    bool compute) {
  const auto* source = document.find_animation_source(clip.source);
  if (!source) {
    if (refusal) *refusal = "The clip's source is missing.";
    return nullptr;
  }
  // Not owning: the document holds the source.
  if (!clip.retarget_map) return std::shared_ptr<const AnimationSource>(std::shared_ptr<const void>{}, source);
  if (computing) return nullptr;
  const auto* map = find_retarget_map(document, *clip.retarget_map);
  if (!map) {
    if (refusal) *refusal = "The clip's Retarget Map no longer exists.";
    return nullptr;
  }
  auto result = retarget_cache().get(document, *map, *source, animation_clip_root_motion(document, clip), compute);
  if (refusal) *refusal = result.refusal;
  return result.played;
}

}  // namespace vecto::core
