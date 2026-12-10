#include "vecto/core/editor_core.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"

#include <algorithm>
#include <cmath>

namespace vecto::core {
namespace {
using Keys = std::vector<AnimationKey>;
constexpr double limit = 1e9;

bool valid_bound(std::optional<double> value) {
  return !value || (std::isfinite(*value) && std::abs(*value) <= limit);
}
bool valid_range(std::optional<double> start, std::optional<double> end) {
  return valid_bound(start) && valid_bound(end) &&
      (!start || !end || *end - *start >= kAnimationKeyFrameGap);
}
double first_frame(const Document& document, const Uuid& owner) {
  const auto* board = document.owning_artboard(owner);
  return (board ? board->timeline : document.timeline()).playback_start;
}
Visibility state_at(const Keys& keys, Visibility base, double frame, bool before = false) {
  if (keys.empty()) return base;
  const auto next = before ? std::ranges::lower_bound(keys, frame, {}, &AnimationKey::frame)
                           : std::ranges::upper_bound(keys, frame, {}, &AnimationKey::frame);
  return static_cast<Visibility>(std::get<std::int64_t>(
      (next == keys.begin() ? keys.front() : *std::prev(next)).value));
}
bool in_range(double frame, std::optional<double> start, std::optional<double> end) {
  return (!start || frame >= *start) && (!end || frame < *end);
}
void put(Keys& keys, const Keys& source, double frame, Visibility value) {
  auto found = std::ranges::find(keys, frame, &AnimationKey::frame);
  if (found == keys.end()) {
    const auto original = std::ranges::find(source, frame, &AnimationKey::frame);
    keys.emplace_back(original == source.end() ? make_uuid_v7() : original->id,
        frame, static_cast<std::int64_t>(value), AnimationInterpolation::step);
  } else found->value = static_cast<std::int64_t>(value);
  std::ranges::sort(keys, {}, &AnimationKey::frame);
}

// Preserve the exact tri-state at the far side, including Inherit. Hold sampling
// also requires a preceding key when cutting into an otherwise unkeyed head.
// Prefer the scene's first frame, keeping a pre-scene anchor only when necessary.
void paint(Keys& keys, Visibility base, double scene_start, std::optional<double> start,
            std::optional<double> end, Visibility value, bool join_visible = false) {
  const Keys source = keys;
  const auto head = state_at(source, base, -limit);
  const auto restore = end ? state_at(source, base, *end) : base;
  // A Show operation joins the neighboring strip's intent rather than creating
  // an On/Inherit seam in an otherwise continuous inherited region.
  if (join_visible && value == Visibility::on) {
    const auto preceding = start ? state_at(source, base, *start, true) : Visibility::off;
    if (preceding != Visibility::off) value = preceding;
    else if (end && restore != Visibility::off) value = restore;
  }
  std::erase_if(keys, [&](const auto& key) { return in_range(key.frame, start, end); });
  const auto preceding_frame = [scene_start](double boundary) {
    return std::max(-limit, boundary - scene_start >= kAnimationKeyFrameGap ? scene_start : boundary - 1);
  };
  if (start && *start > -limit && (source.empty() || *start <= source.front().frame))
    put(keys, source, preceding_frame(*start), head);
  const double at = start.value_or(end ? preceding_frame(*end) : scene_start);
  put(keys, source, at, value);
  if (end) put(keys, source, *end, restore);
  // Only collapse redundant keys touched by this paint, including its restored
  // end boundary. Genuine tri-state changes and outside key identities survive.
  for (auto key = std::next(keys.begin()); key != keys.end();) {
    const bool touched = (!start || key->frame >= *start) && (!end || key->frame <= *end);
    if (touched && key->value == std::prev(key)->value) key = keys.erase(key);
    else ++key;
  }
}

Keys source_keys(const Document& document, const Uuid& owner) {
  if (const auto* track = document.find_container_animation_track(owner, kNodeVisibility)) return track->keys;
  return {};
}
bool install(Document& document, const Uuid& owner, const Keys& keys) {
  if (const auto* current = document.find_container_animation_track(owner, kNodeVisibility)) {
    if (current->keys == keys) return true;
    const auto id = current->id;
    std::vector<TrackKeyRef> erase;
    for (const auto& key : current->keys) erase.push_back({id, key.id});
    if (!erase.empty() && !document.delete_animation_keys(erase)) return false;
  } else if (keys.empty()) return true;
  for (const auto& key : keys)
    if (!document.upsert_animation_key(owner, std::string(kNodeVisibility), key.frame,
        key.value, AnimationInterpolation::step, key.id)) return false;
  return true;
}
ActionResult eligibility(const Document& document, const std::vector<Uuid>& owners) {
  if (owners.empty()) return {false, "Select objects first"};
  for (const auto& owner : owners) {
    if (!animation_component_editable(document, {owner, std::string(kNodeVisibility)}))
      return {false, "An object is missing, locked, or has no visibility property"};
    if (const auto* track = document.find_container_animation_track(owner, kNodeVisibility)) {
      if (!track->enabled) return {false, "Enable the visibility track before editing its ranges"};
      if (track->settings.before != AnimationExtrapolation::hold ||
          track->settings.after != AnimationExtrapolation::hold)
        return {false, "Range editing needs Hold before and after the visibility keys; repeated visibility remains editable as keys"};
    }
  }
  return {true, {}};
}
void retain_boundary_id(Keys& keys, const Keys& source,
                        std::optional<double> old_frame, std::optional<double> new_frame) {
  if (!old_frame || !new_frame) return;
  const auto old = std::ranges::find(source, *old_frame, &AnimationKey::frame);
  auto moved = std::ranges::find(keys, *new_frame, &AnimationKey::frame);
  if (old == source.end() || moved == keys.end()) return;
  for (auto& key : keys) if (&key != &*moved && key.id == old->id) key.id = make_uuid_v7();
  moved->id = old->id;
}
}  // namespace

double TimelineCommands::visibility_region_frame() const noexcept {
  return editor_.timeline_.timeline_selection.visibility_frame.value_or(editor_.timeline_.current_frame);
}
ActionResult TimelineCommands::select_visibility_region(const Uuid& owner, double frame) {
  if (editor_.session_.transaction || !std::isfinite(frame) || !editor_.session_.document.visibility_of(owner))
    return {false, "Finish the active gesture before selecting a visibility region"};
  if (std::ranges::find(editor_.session_.selection.ordered, owner) == editor_.session_.selection.ordered.end()) {
    const auto selected = editor_.session.set_selection(std::vector<Uuid>{owner}, owner, false);
    if (!selected.ok) return selected;
  }
  editor_.timeline_.timeline_selection = {};
  editor_.timeline_.timeline_selection.visibility_frame = frame;
  return {true, {}};
}

ActionResult TimelineCommands::set_visibility_range(const std::vector<Uuid>& owners,
    std::optional<double> start, std::optional<double> end, Visibility value, bool streaming) {
  if (bool(editor_.session_.transaction) != streaming) return {false, "Visibility edits require their own transaction"};
  if (!valid_range(start, end) || (value != Visibility::inherit && value != Visibility::on && value != Visibility::off))
    return {false, "Visibility ranges need ordered finite frame boundaries"};
  const auto before = editor_.snapshot();
  const auto& baseline = streaming ? editor_.session_.transaction->before.document : before.document;
  const auto eligible = eligibility(baseline, owners);
  if (!eligible.ok) return eligible;
  Document candidate = editor_.session_.document;
  for (const auto& owner : owners) {
    auto keys = source_keys(baseline, owner);
    paint(keys, *baseline.visibility_of(owner), first_frame(baseline, owner), start, end, value, true);
    if (!install(candidate, owner, keys)) return {false, "Visibility boundaries are too close to another key"};
  }
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  if (!streaming && editor_.session_.document != before.document) editor_.push_history("Visibility Range", before);
  return {true, {}};
}

ActionResult TimelineCommands::set_visibility_strip_mode(const std::vector<Uuid>& owners, Visibility value) {
  if (editor_.session_.transaction) return {false, "Finish the active gesture before changing visibility mode"};
  if (value != Visibility::on && value != Visibility::inherit)
    return {false, "Visible strips use On or Inherit"};
  const auto eligible = eligibility(editor_.session_.document, owners);
  if (!eligible.ok) return eligible;
  const auto before = editor_.snapshot();
  Document candidate = editor_.session_.document;
  for (const auto& owner : owners) {
    auto keys = source_keys(candidate, owner);
    if (keys.empty()) {
      const auto base = *candidate.visibility_of(owner);
      if (base != Visibility::off && base != value && !candidate.set_visibility({owner}, value))
        return {false, "Cannot change the object's visibility mode"};
    } else {
      for (auto& key : keys)
        if (std::get<std::int64_t>(key.value) != static_cast<std::int64_t>(Visibility::off))
          key.value = static_cast<std::int64_t>(value);
      // Converting an old On/Inherit transition must not leave a redundant key.
      for (auto key = std::next(keys.begin()); key != keys.end();) {
        if (key->value == std::prev(key)->value &&
            std::get<std::int64_t>(key->value) != static_cast<std::int64_t>(Visibility::off))
          key = keys.erase(key);
        else ++key;
      }
      if (!install(candidate, owner, keys)) return {false, "Cannot change the visibility keys"};
    }
  }
  editor_.session_.document = std::move(candidate);
  editor_.evaluate();
  if (editor_.session_.document != before.document) editor_.push_history("Visibility Mode", before);
  return {true, {}};
}

ActionResult TimelineCommands::edit_visibility_region(const std::vector<Uuid>& owners, double frame,
    const VisibilityRegionEdit& edit, bool streaming) {
  std::vector<VisibilityRegionChange> changes;
  for (const auto& owner : owners) changes.push_back({owner, edit, frame});
  return edit_visibility_regions(changes, streaming);
}

ActionResult TimelineCommands::edit_visibility_regions(const std::vector<VisibilityRegionChange>& changes,
    bool streaming) {
  if (bool(editor_.session_.transaction) != streaming) return {false, "Visibility edits require their own transaction"};
  std::vector<Uuid> owners;
  for (const auto& [owner, edit, frame] : changes) {
    if (!std::isfinite(frame) || !valid_bound(edit.start) || !valid_bound(edit.end) ||
        (edit.offset && !std::isfinite(*edit.offset)) ||
        (edit.duration && (!std::isfinite(*edit.duration) || *edit.duration < kAnimationKeyFrameGap)))
      return {false, "Visibility timing must be finite and duration positive"};
    if (std::ranges::find(owners, owner) != owners.end()) return {false, "Select each object only once"};
    owners.push_back(owner);
  }
  const auto before = editor_.snapshot();
  const auto& baseline = streaming ? editor_.session_.transaction->before.document : before.document;
  const auto eligible = eligibility(baseline, owners);
  if (!eligible.ok) return eligible;
  Document candidate = editor_.session_.document;
  double selected_frame = changes.front().frame;
  std::vector<AnimationKeyEdit> linked;
  std::vector<std::pair<Uuid, std::vector<AnimationKey>>> visibility;
  for (const auto& [owner, edit, frame] : changes) {
    const auto regions = visibility_regions(baseline, owner);
    const auto region = visibility_region_at(baseline, owner, frame);
    if (!region.visible) return {false, "Select a visible region on every selected object"};
    auto start = edit.open_start ? std::nullopt : edit.start ? edit.start : region.start;
    auto end = edit.open_end ? std::nullopt : edit.end ? edit.end : region.end;
    const double offset = edit.offset.value_or(0);
    if (start) *start += offset;
    if (end) *end += offset;
    if (edit.duration) {
      if (!start) return {false, "Set a region start before editing duration"};
      end = *start + *edit.duration;
    }
    if (!valid_range(start, end)) return {false, "Visibility boundaries must remain ordered"};
    if (edit.link_keys) {
      const bool bounded = region.start && region.end && start && end;
      const double scale = bounded ? (*end - *start) / (*region.end - *region.start) : 1.0;
      const double pivot = region.start.value_or(region.end.value_or(0));
      const double shift = region.start && start ? *start - *region.start
          : region.end && end ? *end - *region.end : offset;
      for (const auto& track : baseline.container_animation_tracks()) {
        if (track.owner != owner || track.property == kNodeVisibility) continue;
        for (const auto& key : track.keys) {
          if ((region.start && key.frame < *region.start) || (region.end && key.frame > *region.end)) continue;
          auto tangents = key.tangents;
          if (tangents.mode != AnimationTangentMode::automatic) {
            tangents.incoming /= scale; tangents.outgoing /= scale;
          }
          linked.push_back({{track.id, key.id}, pivot + (key.frame - pivot) * scale + shift, key.value, tangents});
        }
      }
    }
    for (const auto& other : regions) {
      if (!other.visible || (other.start == region.start && other.end == region.end)) continue;
      if ((edit.open_start && other.end && region.start && *other.end <= *region.start) ||
          (edit.open_end && other.start && region.end && *other.start >= *region.end)) continue;
      if (start.value_or(-limit) < other.end.value_or(limit) &&
          end.value_or(limit) > other.start.value_or(-limit))
        return {false, "Close the neighboring gap before moving through another visible region"};
    }
    const Keys source = source_keys(baseline, owner);
    Keys keys = source;
    const auto base = *baseline.visibility_of(owner);
    if (start != region.start || end != region.end) {
      const double scene_start = first_frame(baseline, owner);
      // An unkeyed strip is only a timeline-clipped preview. Its first timing edit
      // materializes the edited finite range, without retaining infinite outer tails.
      if (source.empty()) paint(keys, base, scene_start, {}, {}, Visibility::off);
      else paint(keys, base, scene_start, region.start, region.end, Visibility::off);
      const double retained_start = start.value_or(-limit) - offset;
      const double sample = in_range(retained_start, region.start, region.end)
          ? retained_start : region.start.value_or(-limit);
      const auto visible = state_at(source, base, sample);
      paint(keys, base, scene_start, start, end, visible);
      // Retain local Inherit/On changes within the strip. Companion retiming is
      // opt-in; ordinary trimming discards only covered visibility.
      for (const auto& key : source) {
        const double next = key.frame + offset;
        if (in_range(key.frame, region.start, region.end) && in_range(next, start, end)) {
          put(keys, source, next, static_cast<Visibility>(std::get<std::int64_t>(key.value)));
          retain_boundary_id(keys, source, key.frame, next);
        }
      }
      retain_boundary_id(keys, source, region.start, start);
      retain_boundary_id(keys, source, region.end, end);
    }
    visibility.emplace_back(owner, std::move(keys));
    if (owner == owners.front()) selected_frame = std::clamp(frame + offset,
        start.value_or(-limit), end ? *end - kAnimationKeyFrameGap : limit);
  }
  if (!linked.empty() && !candidate.edit_animation_keys(linked, false, nullptr, &baseline))
    return {false, "Linked key retiming rejected without mutation"};
  // Baseline retiming restores the animation collection; install visibility last
  // so it participates in the same candidate without losing its new boundaries.
  for (const auto& [owner, keys] : visibility)
    if (!install(candidate, owner, keys)) return {false, "Visibility boundaries are too close to another key"};
  editor_.session_.document = std::move(candidate);
  editor_.timeline_.timeline_selection.visibility_frame = selected_frame;
  editor_.evaluate();
  if (!streaming && editor_.session_.document != before.document) editor_.push_history("Visibility Region", before);
  return {true, {}};
}
}  // namespace vecto::core
