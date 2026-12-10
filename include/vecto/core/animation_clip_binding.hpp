#pragma once
// Clip bindings across characters (docs/plans/animation-layers-and-clips.md section 6). A source's
// tracks name their slots and the IDs inside their addresses and reference values as captured; a
// clip maps them onto its targets. A duplicated character's clips map through the copy's identity
// table; another compatible character is bound once through a preview plan, never by name while
// playing.
#include "vecto/core/animation_clips.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace vecto::core {
class Document;

// True when any slot or embedded ID differs from its target, so addresses and values need mapping.
[[nodiscard]] bool animation_clip_maps_ids(const AnimationClip&) noexcept;
// A source address in target space, and a target address back in source space.
[[nodiscard]] std::string animation_clip_target_property(const AnimationClip&, std::string_view slot_property);
[[nodiscard]] std::string animation_clip_slot_property(const AnimationClip&, std::string_view target_property);
// A reference value (an object ID) in target space, and back; other values pass unchanged.
[[nodiscard]] AnimationValue animation_clip_target_value(const AnimationClip&, AnimationValueType, AnimationValue);
[[nodiscard]] AnimationValue animation_clip_slot_value(const AnimationClip&, AnimationValueType, AnimationValue);

// The clip as it plays a copy of its character: the same source, container and timing, bound
// through `copied` (old ID text to new ID, as copy_hierarchy_into reports it). None when the copy
// does not hold the clip's lane root.
[[nodiscard]] std::optional<AnimationClip> animation_clip_for_copy(
    const Document&, const AnimationClip&, const std::unordered_map<std::string, Uuid>& copied);

// Applying a source to another character: one row per object the source animates.
enum class AnimationClipSlotStatus : std::uint8_t {
  matched,    // found by name (then parent name), or the root
  chosen,     // picked explicitly
  missing,    // no object of that name
  ambiguous,  // several objects of that name, none singled out by its parent
  shared,     // the same object answers for two slots
  deleted,    // the object the source was made from no longer exists, so it has no name
};
[[nodiscard]] std::string_view animation_clip_slot_status_name(AnimationClipSlotStatus) noexcept;

struct AnimationClipSlotRow final {
  Uuid slot;
  // The object the slot plays in the clip the plan names from; it gives the row its name.
  Uuid reference;
  std::string name;
  std::optional<Uuid> target;
  std::vector<Uuid> candidates;
  AnimationClipSlotStatus status{AnimationClipSlotStatus::missing};
  std::size_t channels{};
};

struct AnimationClipBindingPlan final {
  Uuid source;
  Uuid root;
  // The character the names come from: the lane root of a clip placing the source.
  Uuid reference_root;
  bool same_character{};
  std::vector<AnimationClipSlotRow> rows;
  // Channels that cannot play on the target, described for the preview.
  std::vector<std::string> unresolved;
  // The root's Transform channels in target space: absolute, so they move the character to the
  // source's placement unless Keep Root Placement is on.
  std::vector<std::string> root_channels;
  std::vector<AnimationClipBinding> bindings;
  std::vector<AnimationClipBinding> embedded;
  // Why Apply cannot run; empty when every row and channel resolves.
  std::string refusal;
};

// The binding of `source` onto the character `root`, with `chosen` slot-to-object picks
// overriding the name matches. Read-only; Document::apply_animation_source applies it.
[[nodiscard]] AnimationClipBindingPlan animation_clip_binding_plan(
    const Document&, const Uuid& source, const Uuid& root, const std::vector<AnimationClipBinding>& chosen = {});

}  // namespace vecto::core
