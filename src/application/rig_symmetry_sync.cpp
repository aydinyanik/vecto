#include "rig_symmetry_sync.hpp"

#include "object_intent_edit.hpp"

#include "vecto/core/animation.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/object_constraint.hpp"
#include "vecto/core/rig_binding_weights.hpp"
#include "vecto/core/rig_mirror.hpp"
#include "vecto/core/rig_symmetry.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <utility>

namespace vecto::core {
namespace {

constexpr std::array<std::string_view, 7> kTransformChannels{kTransformPositionX, kTransformPositionY, kTransformRotation,
                                                             kTransformScaleX,    kTransformScaleY,    kTransformOriginX,
                                                             kTransformOriginY};

template <class T> bool same(const T* a, const T* b) { return a == b || (a && b && *a == *b); }

// The (source, target) of a pair whose aspect changed on one side only.
std::optional<std::pair<Uuid, Uuid>> one_side(const RigSymmetryPair& pair, bool first, bool second) {
  if (first == second) return std::nullopt;
  return first ? std::pair{pair.first, pair.second} : std::pair{pair.second, pair.first};
}

bool tracked(std::string_view property) {
  return std::ranges::find(kTransformChannels, property) != kTransformChannels.end() || property.starts_with("bone.") ||
         constraint_tag_property(property);
}

const AnimationTrack* track(const Document& d, const Uuid& owner, std::string_view property) {
  return d.find_container_animation_track(owner, property);
}

const AnimationKey* key_at(const AnimationTrack* track, double frame) {
  if (!track) return nullptr;
  const auto found = std::ranges::find(track->keys, frame, &AnimationKey::frame);
  return found == track->keys.end() ? nullptr : &*found;
}

const BoneIntent* bone_of(const Document& d, const Uuid& id) {
  const auto* group = d.find_group(id);
  return group && group->bone ? &*group->bone : nullptr;
}

const RigBindingIntent* binding_of(const Document& d, const Uuid& id) {
  const auto* bend = d.find_bend(id);
  return bend && bend->kind == DeformerKind::rig_binding ? &bend->rig_binding : nullptr;
}

// A tag's settings: everything but its identity, name, targets, poses and Bones.
ConstraintTag settings_of(ConstraintTag tag) {
  tag.id = {};
  tag.name.clear();
  tag.targets.clear();
  tag.poses = {};
  tag.ik.end_bone = tag.ik.end_target = tag.ik.bend_target = {};
  return tag;
}

bool same_topology(const std::vector<PathContourIntent>& a, const std::vector<PathContourIntent>& b) {
  return std::ranges::equal(a, b, [](const PathContourIntent& x, const PathContourIntent& y) {
    return x.closed == y.closed && x.anchors.size() == y.anchors.size();
  });
}

template <class T> const T* get(const std::optional<T>& value) { return value ? &*value : nullptr; }

const RigSymmetryRecord kNoRecord{};
const RigSymmetryRecord* record_in(const RigSymmetryBaseline* baseline, const Uuid& id) {
  if (!baseline) return &kNoRecord;
  const auto found = baseline->records.find(id);
  return found == baseline->records.end() ? &kNoRecord : &found->second;
}

// Decisions read `current` (the paired state when the sync began) against `base`;
// only the partners being written change in `doc`, and each node is in one pair.
struct Sync final {
  Document& doc;
  const RigSymmetryBaseline* base{};
  const RigSymmetryBaseline* current{};
  RigSymmetrySync result;

  const RigSymmetryRecord* was(const Uuid& id) const { return record_in(base, id); }
  const RigSymmetryRecord* now(const Uuid& id) const { return record_in(current, id); }

  // --- Transforms ---------------------------------------------------------------
  void apply_transform(const RigSymmetryPair& pair, const Uuid& source, const Uuid& target) {
    if (!doc.transform_of(source) || !doc.transform_of(target)) return;
    auto value = *doc.transform_of(source);
    if (pair.kind == RigSymmetryKind::mirror) mirror_transform(value, pair.reflection, rig_mirror_frame(doc, source));
    value.prefixes = doc.transform_of(target)->prefixes;  // the partner keeps its own transform stack
    if (value == *doc.transform_of(target)) return;
    if (replace_object_transform(doc, doc, target, [&](TransformIntent& t) { t = value; }) == TransformReplace::replaced)
      result.changed = true;
  }
  void transform(const RigSymmetryPair& pair) {
    const auto side = one_side(pair, !same(doc.transform_of(pair.first), get(was(pair.first)->transform)),
                               !same(doc.transform_of(pair.second), get(was(pair.second)->transform)));
    if (side) apply_transform(pair, side->first, side->second);
  }

  // A transform channel at `frame`: its enabled track, else the authored value.
  double channel_at(const Uuid& owner, std::string_view property, double frame) const {
    if (const auto* found = now(owner)->track(property); found && found->enabled)
      if (const auto value = sample_track(*found, frame); value && std::holds_alternative<double>(*value))
        return std::get<double>(*value);
    const auto base_value = animation_base_value(doc, owner, property);
    return base_value && std::holds_alternative<double>(*base_value) ? std::get<double>(*base_value) : 0.0;
  }

  // Keys of one transform channel added, changed or removed on the source move to the
  // partner at the same frames, mirrored; the partner's other keys stay.
  void transform_keys(const RigSymmetryPair& pair, std::string_view property) {
    const auto side = one_side(pair, !same(now(pair.first)->track(property), was(pair.first)->track(property)),
                               !same(now(pair.second)->track(property), was(pair.second)->track(property)));
    if (!side) return;
    const auto& [source, target] = *side;
    const auto* after = now(source)->track(property);
    const auto* before = was(source)->track(property);
    std::vector<double> frames;
    if (after)
      for (const auto& key : after->keys)
        if (!same(key_at(before, key.frame), &key)) frames.push_back(key.frame);
    if (before)
      for (const auto& key : before->keys)
        if (!key_at(after, key.frame)) frames.push_back(key.frame);
    const auto* existing = now(target)->track(property);
    if (after && existing && after->enabled != existing->enabled)
      result.changed |= doc.set_animation_track_enabled(existing->id, after->enabled);
    if (frames.empty()) return;
    const bool frame_kind = rig_mirror_frame(doc, source);
    const std::string_view other = property == kTransformPositionX ? kTransformPositionY
                                 : property == kTransformPositionY ? kTransformPositionX : std::string_view{};
    std::optional<AnimationTrack> merged;
    std::vector<TrackKeyRef> removed;
    for (const double frame : frames) {
      if (const auto* key = key_at(after, frame)) {
        if (!merged) merged = AnimationTrack{{}, target, std::string(property), after->value_type, after->enabled, {},
                                             after->color_hue_route, after->settings};
        auto copy = *key;
        if (pair.kind == RigSymmetryKind::mirror && rig_mirrored_channel(property))
          mirror_transform_key(copy, property, other.empty() ? 0.0 : channel_at(source, other, frame), pair.reflection,
                               frame_kind);
        merged->keys.push_back(std::move(copy));
      } else if (const auto* old = key_at(existing, frame)) {
        removed.push_back({existing->id, old->id});
      }
    }
    const bool partner_track = existing != nullptr;
    if (!removed.empty()) result.changed |= doc.delete_animation_keys(removed);
    if (!merged) return;
    std::ranges::sort(merged->keys, {}, &AnimationKey::frame);
    // Without a partner track the pasted keys start one; with one they merge into it.
    result.changed |= doc.paste_animation_track(*merged, {target, std::string(property)},
                                                partner_track && track(doc, target, property) ? std::optional{0.0}
                                                                                              : std::nullopt);
  }

  // --- Bone settings ------------------------------------------------------------
  void apply_bone(const RigSymmetryPair& pair, const Uuid& source, const Uuid& target) {
    const auto* from = bone_of(doc, source);
    if (!from || !bone_of(doc, target)) return;
    auto value = *from;
    if (pair.kind == RigSymmetryKind::mirror) {
      value.rest.position = reflect_point(pair.reflection, value.rest.position);
      value.rest.rotation = 2 * pair.reflection.angle - value.rest.rotation;
      const double low = value.limit_min, high = value.limit_max;
      value.limit_min = -high;
      value.limit_max = -low;
    }
    auto group = *doc.find_group(target);
    // Overlap order is side-specific: mirroring an arm must not put both arms
    // at the same depth or overwrite the opposite side's authored value.
    value.in_front = group.bone->in_front;
    // Each side holds its own pose through Setup Mode.
    value.held_pose = group.bone->held_pose;
    if (*group.bone == value) return;
    group.bone = value;
    result.changed |= doc.replace_group(target, std::move(group));
  }
  void bone(const RigSymmetryPair& pair) {
    const auto changed = [&](const Uuid& id) {
      const auto* current = bone_of(doc, id);
      const auto* before = get(was(id)->bone);
      if (!current || !before) return current != before;
      auto value = *current;
      value.in_front = before->in_front;
      return value != *before;
    };
    const auto side = one_side(pair, changed(pair.first), changed(pair.second));
    if (side) apply_bone(pair, side->first, side->second);
  }

  // --- Constraint tag settings --------------------------------------------------
  // Tag `i` of the source onto the partner's tag `i` of the same kind.
  static bool merge_tag(const ConstraintTag& source, ConstraintTag& destination) {
    if (source.kind != destination.kind) return false;
    auto value = settings_of(source);
    value.id = destination.id;
    value.name = destination.name;
    value.targets = destination.targets;
    value.poses = destination.poses;
    value.ik.end_bone = destination.ik.end_bone;
    value.ik.end_target = destination.ik.end_target;
    value.ik.bend_target = destination.ik.bend_target;
    value.ik.end_offset = -value.ik.end_offset;
    if (value.kind == ObjectConstraintKind::spring_chain)
      value.settings.gravity_angle = std::remainder(180 - value.settings.gravity_angle, 360.0);
    if (value == destination) return false;
    destination = std::move(value);
    return true;
  }
  void apply_tags(const Uuid& source, const Uuid& target) {
    const auto* from = doc.object_constraints.find(source);
    const auto* to = doc.object_constraints.find(target);
    if (!from || !to || from->tags.size() != to->tags.size()) return;
    auto tags = to->tags;
    bool written = false;
    for (std::size_t i = 0; i < tags.size(); ++i) written |= merge_tag(from->tags[i], tags[i]);
    if (written) result.changed |= doc.object_constraints.set(target, std::move(tags));
  }
  void constraint_tags(const RigSymmetryPair& pair) {
    const auto* first = doc.object_constraints.find(pair.first);
    const auto* second = doc.object_constraints.find(pair.second);
    if (!first || !second || first->tags.size() != second->tags.size()) return;
    const auto* was_first = get(was(pair.first)->constraints);
    const auto* was_second = get(was(pair.second)->constraints);
    auto to_second = second->tags, to_first = first->tags;
    bool forward = false, backward = false;
    for (std::size_t i = 0; i < first->tags.size(); ++i) {
      const auto changed = [&](const ObjectConstraints& now, const ObjectConstraints* before) {
        return !before || before->tags.size() <= i || !(settings_of(now.tags[i]) == settings_of(before->tags[i]));
      };
      const auto side = one_side(pair, changed(*first, was_first), changed(*second, was_second));
      if (!side) continue;
      if (side->first == pair.first) forward |= merge_tag(first->tags[i], to_second[i]);
      else backward |= merge_tag(second->tags[i], to_first[i]);
    }
    if (forward) result.changed |= doc.object_constraints.set(pair.second, std::move(to_second));
    if (backward) result.changed |= doc.object_constraints.set(pair.first, std::move(to_first));
  }

  // A Bone or constraint tag setting's address on the partner (limits swap), if it has one.
  std::optional<std::string> partner_setting(const Uuid& source, const Uuid& target, const std::string& property) const {
    if (property == kBoneInFront) return std::nullopt;
    if (property == "bone.limit.min") return "bone.limit.max";
    if (property == "bone.limit.max") return "bone.limit.min";
    if (property.starts_with("bone.")) return property;
    const auto tag = constraint_tag_of_address(property);
    if (!tag || property.find(".target.") != std::string::npos) return std::nullopt;
    const auto* from = doc.object_constraints.find(source);
    const auto* to = doc.object_constraints.find(target);
    if (!from || !to) return std::nullopt;
    const auto at = std::ranges::find(from->tags, *tag, &ConstraintTag::id);
    const auto index = std::size_t(at - from->tags.begin());
    if (at == from->tags.end() || index >= to->tags.size() || to->tags[index].kind != at->kind) return std::nullopt;
    auto mapped = property;
    mapped.replace(mapped.find(tag->text()), tag->text().size(), to->tags[index].id.text());
    return mapped;
  }

  // Keys of Bone and constraint tag settings follow whole tracks.
  void setting_tracks(const RigSymmetryPair& pair) {
    for (const auto& [source, target] : {std::pair{pair.first, pair.second}, std::pair{pair.second, pair.first}}) {
      std::vector<std::string> properties;
      const auto add = [&](const std::string& property) {
        if ((property.starts_with("bone.") || constraint_tag_property(property)) &&
            std::ranges::find(properties, property) == properties.end())
          properties.push_back(property);
      };
      for (const auto& entry : now(source)->tracks) add(entry.property);
      for (const auto& entry : was(source)->tracks) add(entry.property);
      for (const auto& property : properties) {
        const auto* after = now(source)->track(property);
        if (same(after, was(source)->track(property))) continue;
        const auto mapped = partner_setting(source, target, property);
        if (!mapped || !same(now(target)->track(*mapped), was(target)->track(*mapped))) continue;
        if (!after) {
          if (const auto* existing = now(target)->track(*mapped)) result.changed |= doc.delete_animation_track(existing->id);
          continue;
        }
        auto copy = *after;
        for (auto& key : copy.keys) mirror_setting_key(key, property);
        result.changed |= doc.paste_animation_track(copy, {target, *mapped});
      }
    }
  }

  // --- Path points --------------------------------------------------------------
  // By index: a paired path is identical in its own space (mirrored leaf artwork
  // flips through its transform), so positions move by the source's change and
  // handles, point types and corners follow it.
  void path(const RigSymmetryPair& pair) {
    const auto* first = doc.find_path(pair.first);
    const auto* second = doc.find_path(pair.second);
    const auto* was_first = get(was(pair.first)->contours);
    const auto* was_second = get(was(pair.second)->contours);
    if (!first || !second || !was_first || !was_second) return;
    const auto side = one_side(pair, first->contours != *was_first, second->contours != *was_second);
    if (!side) return;
    const bool forward = side->first == pair.first;
    const auto& now = (forward ? first : second)->contours;
    const auto& before = forward ? *was_first : *was_second;
    auto partner = *(forward ? second : first);
    if (!same_topology(now, before) || !same_topology(now, partner.contours)) {
      result.paused_path = true;
      return;
    }
    for (std::size_t c = 0; c < now.size(); ++c)
      for (std::size_t a = 0; a < now[c].anchors.size(); ++a) {
        const auto& to = now[c].anchors[a];
        const auto& from = before[c].anchors[a];
        auto& out = partner.contours[c].anchors[a];
        if (to.position != from.position)
          out.position = {out.position.x + to.position.x - from.position.x, out.position.y + to.position.y - from.position.y};
        if (to.incoming != from.incoming) out.incoming = to.incoming;
        if (to.outgoing != from.outgoing) out.outgoing = to.outgoing;
        if (to.type != from.type) out.type = to.type;
        if (to.corner_radius != from.corner_radius) out.corner_radius = to.corner_radius;
      }
    result.changed |= doc.replace_path(side->second, std::move(partner));
  }

  // --- Painted weights ----------------------------------------------------------
  // Each part and route Bone maps to its partner.
  void weights(const RigSymmetryPair& pair) {
    const auto* first = binding_of(doc, pair.first);
    const auto* second = binding_of(doc, pair.second);
    if (!first || !second || !was(pair.first)->binding || !was(pair.second)->binding) return;
    const auto changed = [](const RigBindingIntent& now, const std::shared_ptr<const RigBindingWeights>& before) {
      return now.weights != before && !same(now.weights.get(), before.get());
    };
    const auto side = one_side(pair, changed(*first, was(pair.first)->weights), changed(*second, was(pair.second)->weights));
    if (!side) return;
    const auto& source = side->first == pair.first ? *first : *second;
    const auto& target = side->first == pair.first ? *second : *first;
    if (!source.weights || source.route.size() != target.route.size()) return;
    // Route Bone j of the partner reads the source Bone it mirrors.
    std::vector<std::size_t> order;
    for (const auto& bone : target.route) {
      const auto at = std::ranges::find_if(source.route, [&](const RigBindingBone& entry) {
        return doc.rig_symmetry.partner_of(entry.bone) == bone.bone;
      });
      if (at == source.route.end()) return;
      order.push_back(std::size_t(at - source.route.begin()));
    }
    std::vector<Uuid> parts;
    for (const auto& part : source.weights->parts) {
      const auto partner = doc.rig_symmetry.partner_of(part.part);
      if (!partner) return;
      parts.push_back(*partner);
    }
    std::shared_ptr<const RigBindingWeights> mirrored;
    bool identity = true;
    for (std::size_t j = 0; j < order.size(); ++j) identity &= order[j] == j;
    if (identity) {
      mirrored = rename_rig_weight_parts(*source.weights, parts);
    } else {
      auto reordered = source.weights->parts;
      for (std::size_t p = 0; p < reordered.size(); ++p) {
        reordered[p].part = parts[p];
        for (std::size_t j = 0; j < order.size(); ++j) reordered[p].bones[j] = source.weights->parts[p].bones[order[j]];
      }
      mirrored = make_rig_binding_weights(std::move(reordered));
    }
    auto bend = *doc.find_bend(side->second);
    bend.rig_binding.weights = std::move(mirrored);
    result.changed |= doc.replace_bend(side->second, std::move(bend));
  }
};

}  // namespace

const AnimationTrack* RigSymmetryRecord::track(std::string_view property) const noexcept {
  const auto found = std::ranges::find(tracks, property, &AnimationTrack::property);
  return found == tracks.end() ? nullptr : &*found;
}

RigSymmetryBaseline record_rig_symmetry(const Document& document) {
  RigSymmetryBaseline baseline;
  baseline.pairs = document.rig_symmetry.all();
  const auto record = [&](const Uuid& id) -> RigSymmetryRecord& {
    auto& entry = baseline.records[id];
    if (const auto* transform = document.transform_of(id)) entry.transform = *transform;
    if (const auto* bone = bone_of(document, id)) entry.bone = *bone;
    if (const auto* constraints = document.object_constraints.find(id)) entry.constraints = *constraints;
    if (const auto* path = document.find_path(id)) entry.contours = path->contours;
    if (const auto* binding = binding_of(document, id)) {
      entry.binding = true;
      entry.weights = binding->weights;
    }
    return entry;
  };
  for (const auto& pair : baseline.pairs) {
    record(pair.first);
    record(pair.second);
  }
  for (const auto& track : document.base_animation_tracks())
    if (const auto found = baseline.records.find(track.owner); found != baseline.records.end() && tracked(track.property))
      found->second.tracks.push_back(track);
  return baseline;
}

RigSymmetrySync sync_rig_symmetry(Document& document, RigSymmetryBaseline& baseline, bool transforms) {
  auto current = record_rig_symmetry(document);
  Sync sync{document, &baseline, &current, {}};
  // Pairs may be written while iterating: work on a copy of the list.
  const auto pairs = document.rig_symmetry.all();
  for (const auto& pair : pairs) {
    if (std::ranges::find(baseline.pairs, pair) == baseline.pairs.end() || !document.contains_node(pair.first) ||
        !document.contains_node(pair.second))
      continue;
    if (transforms) {
      sync.transform(pair);
      for (const auto property : kTransformChannels) sync.transform_keys(pair, property);
    }
    sync.bone(pair);
    sync.constraint_tags(pair);
    sync.setting_tracks(pair);
    sync.path(pair);
    sync.weights(pair);
  }
  baseline = sync.result.changed ? record_rig_symmetry(document) : std::move(current);
  return sync.result;
}

std::optional<RigReflection> rig_pair_reflection(const Document& shown, const Uuid& a, const Uuid& b,
                                               const std::function<bool(const Uuid&, const Uuid&)>& paired) {
  const auto above = shown.parent_of(a), partner_above = shown.parent_of(b);
  if (above != partner_above) {
    if (above && partner_above && paired(*above, *partner_above)) return kRigChildReflection;
    return std::nullopt;
  }
  const auto* board = shown.owning_artboard(a);
  const auto parent_world = above && shown.find_group(*above) ? shown.world_matrix(*above)
                            : board ? std::optional{affine_from(board->transform)} : std::nullopt;
  const auto world = shown.world_matrix(a), partner_world = shown.world_matrix(b);
  if (!parent_world || !world || !partner_world) return std::nullopt;
  const auto p = transform_point(*world, shown.transform_of(a)->origin);
  const auto q = transform_point(*partner_world, shown.transform_of(b)->origin);
  return parent_reflection(*parent_world, {(p.x + q.x) / 2, (p.y + q.y) / 2});
}

bool mirror_rig_pair(Document& document, const RigSymmetryPair& pair, const Uuid& source) {
  if (source != pair.first && source != pair.second) return false;
  const auto target = source == pair.first ? pair.second : pair.first;
  Sync sync{document, nullptr, nullptr, {}};
  sync.apply_transform(pair, source, target);
  sync.apply_bone(pair, source, target);
  sync.apply_tags(source, target);
  return sync.result.changed;
}

}  // namespace vecto::core
