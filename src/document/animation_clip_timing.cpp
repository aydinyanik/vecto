// Clip timing commands for the Document: retiming, Split, duplicate, Make Unique and placing a
// source again. Every edit is validated whole before anything changes.
#include "vecto/core/animation_clip_binding.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_intents.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <utility>

namespace vecto::core {
namespace {

std::string timing_refusal(const AnimationClipTiming& timing) {
  AnimationClip probe;
  set_animation_clip_timing(probe, timing);
  if (animation_clip_timing_valid(probe)) return {};
  if (timing.end <= timing.start) return "A clip needs at least some length.";
  if (timing.repeat && timing.cycle_end <= timing.cycle_start) return "A clip with a single key cannot repeat.";
  if (timing.repeat) return "A repeating clip needs None before and after.";
  return "That clip timing is not valid.";
}

std::vector<Uuid> clip_owners(const Document& document, const std::vector<Uuid>& clips) {
  std::vector<Uuid> owners;
  for (const auto& id : clips)
    if (const auto* clip = document.find_animation_clip(id))
      for (const auto& target : animation_clip_targets(*clip))
        if (std::ranges::find(owners, target) == owners.end()) owners.push_back(target);
  return owners;
}

}  // namespace

std::string Document::set_animation_clip_timings(const std::vector<std::pair<Uuid, AnimationClipTiming>>& edits) {
  if (edits.empty()) return {};
  Document candidate = *this;
  std::vector<Uuid> changed;
  for (const auto& [id, timing] : edits) {
    if (!candidate.find_animation_clip(id)) return "That clip no longer exists.";
    if (auto refusal = timing_refusal(timing); !refusal.empty()) return refusal;
    auto& clips = candidate.mutable_animation_clip_library().clips;
    set_animation_clip_timing(*std::ranges::find(clips, id, &AnimationClip::id), timing);
    changed.push_back(id);
  }
  if (auto refusal = animation_clip_overlap_refusal(candidate, changed); !refusal.empty()) return refusal;
  const bool same = std::ranges::all_of(edits, [&](const auto& edit) {
    return animation_clip_timing(*find_animation_clip(edit.first)) == edit.second;
  });
  if (same) return {};
  *this = std::move(candidate);
  mark_object_changed(clip_owners(*this, changed));
  return {};
}

bool Document::set_animation_clip_blend(const Uuid& id, double blend_in, double blend_out) {
  const auto* clip = find_animation_clip(id);
  if (!clip || !std::isfinite(blend_in) || !std::isfinite(blend_out) || blend_in < 0.0 || blend_out < 0.0) return false;
  if (clip->blend_in == blend_in && clip->blend_out == blend_out) return true;
  const auto targets = animation_clip_targets(*clip);
  auto& edited = *std::ranges::find(mutable_animation_clip_library().clips, id, &AnimationClip::id);
  edited.blend_in = blend_in;
  edited.blend_out = blend_out;
  mark_object_changed(targets);
  return true;
}

std::string Document::split_animation_clip(const Uuid& id, double frame, Uuid* created) {
  const auto* clip = find_animation_clip(id);
  if (!clip) return "That clip no longer exists.";
  if (!std::isfinite(frame) || frame <= clip->start || frame >= clip->end)
    return "Move the playhead inside the clip to split it there.";
  // The mapping is copied unchanged, so the loop phase survives any split, even between frames.
  AnimationClip right = *clip;
  right.id = make_uuid_v7();
  right.start = frame;
  right.before = AnimationClipPolicy::none;
  right.blend_in = 0.0;
  auto& clips = mutable_animation_clip_library().clips;
  auto& left = *std::ranges::find(clips, id, &AnimationClip::id);
  left.end = frame;
  left.after = AnimationClipPolicy::none;
  left.blend_out = 0.0;
  const auto new_id = right.id;
  clips.push_back(std::move(right));
  if (created) *created = new_id;
  mark_object_changed(clip_owners(*this, {id}));
  return {};
}

std::string Document::duplicate_animation_clips(const std::vector<Uuid>& ids, std::optional<double> offset,
                                                std::vector<Uuid>* created) {
  if (ids.empty()) return "Select a clip to duplicate.";
  if (offset && !std::isfinite(*offset)) return "That offset is not valid.";
  Document candidate = *this;
  std::vector<Uuid> copies;
  for (const auto& id : ids) {
    const auto* clip = candidate.find_animation_clip(id);
    if (!clip) return "That clip no longer exists.";
    AnimationClip copy = *clip;
    copy.id = make_uuid_v7();
    // A placed copy plays only where it is; inheriting would reach over its neighbours.
    copy.before = AnimationClipPolicy::none;
    copy.after = AnimationClipPolicy::none;
    const double shift = offset ? *offset : clip->end - clip->start;
    set_animation_clip_timing(copy, animation_clip_moved(animation_clip_timing(copy), shift));
    copies.push_back(copy.id);
    candidate.mutable_animation_clip_library().clips.push_back(std::move(copy));
  }
  if (auto refusal = animation_clip_overlap_refusal(candidate, copies); !refusal.empty()) return refusal;
  *this = std::move(candidate);
  if (created) *created = copies;
  mark_object_changed(clip_owners(*this, copies));
  return {};
}

std::string Document::make_animation_clips_unique(const std::vector<Uuid>& ids) {
  if (ids.empty()) return "Select a clip to make unique.";
  Document candidate = *this;
  for (const auto& id : ids) {
    const auto* clip = candidate.find_animation_clip(id);
    if (!clip) return "That clip no longer exists.";
    const auto* source = candidate.find_animation_source(clip->source);
    if (!source) return "The clip's source is missing.";
    const auto uses = std::ranges::count(candidate.animation_clips(), source->id, &AnimationClip::source);
    if (uses <= 1) continue;
    // New track and key identities; the slots stay, so the copy binds the same objects.
    AnimationSource copy = *source;
    copy.id = make_uuid_v7();
    for (int number = 2;; ++number) {
      auto name = source->name + " " + std::to_string(number);
      if (std::ranges::none_of(candidate.animation_sources(), [&](const AnimationSource& entry) { return entry.name == name; })) {
        copy.name = std::move(name);
        break;
      }
    }
    for (auto& track : copy.tracks) {
      track.id = make_uuid_v7();
      for (auto& key : track.keys) key.id = make_uuid_v7();
    }
    // GAME-031: the copy's events get their own identities too.
    for (auto& event : copy.events) event.id = make_uuid_v7();
    auto& library = candidate.mutable_animation_clip_library();
    const auto copy_id = copy.id;
    library.sources.push_back(std::move(copy));
    std::ranges::find(library.clips, id, &AnimationClip::id)->source = copy_id;
  }
  *this = std::move(candidate);
  return {};
}

std::string Document::place_animation_source(const Uuid& source_id, const std::optional<Uuid>& layer_id, double start,
                                             Uuid* created) {
  const auto* source = find_animation_source(source_id);
  if (!source) return "That clip source no longer exists.";
  for (const auto& track : source->tracks)
    if (!contains_node(track.owner))
      return "An object this source animates no longer exists, so it cannot be placed.";
  for (const auto& sheet : source->sheets)
    if (!contains_node(sheet.layer))
      return "A Drawing Layer this source shows no longer exists, so it cannot be placed.";
  AnimationClip clip;
  clip.id = make_uuid_v7();
  clip.source = source_id;
  clip.layer = layer_id;
  std::vector<Uuid> targets;
  for (const auto& track : source->tracks)
    if (std::ranges::find(targets, track.owner) == targets.end()) targets.push_back(track.owner);
  for (const auto& sheet : source->sheets)
    if (std::ranges::find(targets, sheet.layer) == targets.end()) targets.push_back(sheet.layer);
  if (targets.empty()) return "This source holds no keys.";
  for (const auto& target : targets) clip.bindings.push_back({target, target});
  // A drawing that no longer exists stays unbound and shows as a blank.
  for (const auto& sheet : source->sheets)
    for (const auto& exposure : sheet.exposures)
      if (!exposure.drawing.text().empty() && contains_node(exposure.drawing) &&
          !animation_clip_binding_for_slot(clip, exposure.drawing))
        clip.bindings.push_back({exposure.drawing, exposure.drawing});
  // The lane root is the nearest object holding every target.
  std::vector<Uuid> chain;
  for (std::optional<Uuid> cursor = targets.front(); cursor; cursor = parent_of(*cursor)) chain.push_back(*cursor);
  std::size_t depth = 0;
  for (const auto& target : targets) {
    std::size_t found = chain.size();
    for (std::optional<Uuid> cursor = target; cursor && found == chain.size(); cursor = parent_of(*cursor))
      if (const auto at = std::ranges::find(chain, *cursor); at != chain.end()) found = static_cast<std::size_t>(at - chain.begin());
    if (found == chain.size()) return "The objects this source animates are not on one artboard.";
    depth = std::max(depth, found);
  }
  clip.root = chain[depth];
  if (!contains_node(clip.root)) clip.root = targets.front();
  return place_animation_clip(std::move(clip), start, created);
}

std::string Document::apply_animation_source(const Uuid& source, const Uuid& root, const std::optional<Uuid>& layer,
                                             double start, const std::vector<AnimationClipBinding>& chosen,
                                             std::optional<RootMotion> root_motion,
                                             const std::optional<Uuid>& retarget_map, Uuid* created) {
  AnimationClip clip;
  clip.id = make_uuid_v7();
  clip.source = source;
  clip.layer = layer;
  clip.root = root;
  clip.root_motion = root_motion;
  if (retarget_map) {
    const auto* map = find_retarget_map(*this, *retarget_map);
    if (!map) return "That Retarget Map no longer exists.";
    if (map->target != root) return "That Retarget Map plays on another character.";
    const auto* stored = find_animation_source(source);
    if (!stored) return "That clip source no longer exists.";
    if (auto refusal = retarget_map_report(*this, *map, stored).refusal; !refusal.empty()) return refusal;
    clip.retarget_map = *retarget_map;
    for (const auto& target : retarget_clip_targets(*this, *map)) clip.bindings.push_back({target, target});
  } else {
    const auto plan = animation_clip_binding_plan(*this, source, root, chosen);
    if (!plan.refusal.empty()) return plan.refusal;
    clip.bindings = plan.bindings;
    clip.embedded = plan.embedded;
  }
  // The clip plays the way the source already plays on another lane (its own character's first):
  // the same cycle, length and Repeat, from `start`.
  const AnimationClip* reference = nullptr;
  const auto source_character = retarget_map ? find_retarget_map(*this, *retarget_map)->source : Uuid{};
  for (const auto& placed : animation_clips()) {
    if (placed.source != source || placed.root == root) continue;
    if (!reference || placed.root == source_character) reference = &placed;
    if (placed.root == source_character) break;
  }
  const auto timing = reference ? std::optional{animation_clip_moved(animation_clip_timing(*reference),
                                                                     start - reference->start)}
                                : std::nullopt;
  Uuid placed;
  if (auto refusal = place_animation_clip(std::move(clip), start, &placed); !refusal.empty()) return refusal;
  if (created) *created = placed;
  // Where that timing would overlap a third clip, the clip keeps the source's own length.
  if (timing) (void)set_animation_clip_timings({{placed, *timing}});
  return {};
}

std::string Document::place_animation_clip(AnimationClip clip, double start, Uuid* created) {
  if (!std::isfinite(start)) return "That start frame is not valid.";
  std::string unplayable;
  const auto played = animation_clip_played_source(*this, clip, &unplayable);
  const auto* source = played.get();
  if (!source) return unplayable.empty() ? std::string("That clip source no longer exists.") : unplayable;
  const AnimationLayer* layer = clip.layer ? find_animation_layer(*clip.layer) : nullptr;
  if (clip.layer && !layer) return "That layer no longer exists.";
  // Values relative to a layer cannot be absolute on Base.
  if (!layer && !source->references.empty())
    return "This source was made on a layer and holds offsets, so it can only play on a layer.";
  // Drawing Layer exposures play on Base; the layer and the drawings they show are bound with it.
  if (layer && !source->sheets.empty()) return "This source holds Drawing Layer exposures, which play on Base only.";
  if (layer)
    for (const auto& track : source->tracks) {
      const auto* binding = animation_clip_binding_for_slot(clip, track.owner);
      if (!binding) continue;
      const auto property = animation_clip_target_property(clip, track.property);
      if (auto refusal = animation_layer_holdable_refusal(*this, *layer, binding->target, property); !refusal.empty())
        return refusal;
    }
  // A source captured at another rate keeps its original speed: C = (b - a) * B / F.
  const auto* artboard = owning_artboard(clip.root);
  const double fps = artboard ? timeline(artboard->id).fps : timeline().fps;
  clip.cycle_start = source->range_start;
  clip.cycle_end = source->range_end;
  clip.cycle_length = (source->range_end - source->range_start) * fps / source->capture_fps;
  clip.origin = start;
  clip.start = start;
  clip.end = start + clip.cycle_length + 1.0;
  const auto targets = animation_clip_targets(clip);
  const auto id = clip.id;
  Document candidate = *this;
  candidate.mutable_animation_clip_library().clips.push_back(std::move(clip));
  if (auto refusal = animation_clip_overlap_refusal(candidate, {id}); !refusal.empty()) return refusal;
  *this = std::move(candidate);
  if (created) *created = id;
  mark_object_changed(targets);
  return {};
}

void Document::copy_animation_clips(const std::unordered_map<std::string, Uuid>& copied) {
  std::vector<AnimationClip> copies;
  std::vector<AnimationTrack> controls;
  for (const auto& clip : animation_clips()) {
    auto copy = animation_clip_for_copy(*this, clip, copied);
    if (!copy) continue;
    // Keyed Blend In and Blend Out go with it.
    for (const auto& track : base_animation_tracks()) {
      if (track.owner != clip.id) continue;
      auto control = track;
      control.id = make_uuid_v7();
      control.owner = copy->id;
      for (auto& key : control.keys) key.id = make_uuid_v7();
      controls.push_back(std::move(control));
    }
    copies.push_back(std::move(*copy));
  }
  if (copies.empty()) return;
  std::vector<Uuid> targets;
  for (auto& copy : copies) {
    for (const auto& target : animation_clip_targets(copy)) targets.push_back(target);
    mutable_animation_clip_library().clips.push_back(std::move(copy));
  }
  for (auto& control : controls) mutable_animation_tracks().push_back(std::move(control));
  mark_object_changed(targets);
}

}  // namespace vecto::core
