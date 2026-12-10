#pragma once
// Animation clips: a source holds keyed channels in its own frames; a clip places that source on
// Base or on an animation layer, mapped into scene frames. Source tracks never enter the Base
// vector. docs/plans/animation-layers-and-clips.md (sections 2, 3 and 5) owns the semantics.
#include "vecto/core/animation_layers.hpp"
#include "vecto/core/drawing_sheet.hpp"
#include "vecto/core/retarget_map.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

// Blend In and Blend Out control channels live in Base in scene time, owned by the clip.
inline constexpr std::string_view kAnimationClipPrefix = "animation_clip.";
inline constexpr std::string_view kAnimationClipBlendIn = "animation_clip.blend_in";
inline constexpr std::string_view kAnimationClipBlendOut = "animation_clip.blend_out";
[[nodiscard]] constexpr bool animation_clip_control_property(std::string_view property) noexcept {
  return property.starts_with(kAnimationClipPrefix);
}

// A channel a Base clip can hold: every keyable channel except layer and clip controls. A clip on
// a layer holds what the layer can (animation_layer_channel_supported).
[[nodiscard]] constexpr bool animation_clip_channel_supported(std::string_view property) noexcept {
  return !property.empty() && !animation_layer_control_property(property) && !animation_clip_control_property(property);
}

// What a clip contributes outside its coverage. Inherit keeps mapping and lets each track apply
// its own extrapolation; None contributes nothing there.
enum class AnimationClipPolicy : std::uint8_t { none, inherit };

[[nodiscard]] constexpr std::string_view animation_clip_policy_name(AnimationClipPolicy policy) noexcept {
  return policy == AnimationClipPolicy::inherit ? "inherit" : "none";
}
[[nodiscard]] constexpr std::optional<AnimationClipPolicy> parse_animation_clip_policy(std::string_view text) noexcept {
  if (text == "inherit") return AnimationClipPolicy::inherit;
  if (text == "none") return AnimationClipPolicy::none;
  return std::nullopt;
}

// The pseudo-channel a clip's Drawing Layer exposures answer to, so coverage, Inherit, overlap and
// record refusals treat them like a Step track. Only Base clips hold it.
inline constexpr std::string_view kAnimationClipDrawingExposures = "drawing.exposures";

// One Drawing Layer's exposures in source frames. `layer` and each exposure's drawing are binding
// slots, resolved through the clip's bindings like track owners.
struct AnimationSourceSheet final {
  Uuid layer;
  std::vector<DrawingExposure> exposures;
  friend bool operator==(const AnimationSourceSheet&, const AnimationSourceSheet&) = default;
};

// GAME-031: an event of an Action (docs/plans/game-character-runtime.md): a named moment in source
// frames with three payload values that a game receives when playback passes it. Events are
// time-located records like keys, not properties, so they are never animated (owner decision D5).
// Several events may share a name (a footstep at frame 4 and frame 16).
inline constexpr std::size_t kAnimationSourceEvents = 1024;  // per source
inline constexpr std::size_t kAnimationEventName = 128;      // bytes
inline constexpr std::size_t kAnimationEventText = 1024;     // bytes
struct AnimationEvent final {
  Uuid id;
  std::string name;
  double frame{};  // source frames, inside the source's range
  std::int32_t integer{};
  double number{};  // finite, within the 32-bit float range the game format stores
  std::string text;
  friend bool operator==(const AnimationEvent&, const AnimationEvent&) = default;
};
// A name that is not empty and not too long, a finite frame, a finite number a 32-bit float holds
// and a text that is not too long. The frame's range is checked against the source separately.
[[nodiscard]] bool valid_animation_event(const AnimationEvent&) noexcept;
// The fields an event edit sets on every edited event; unset fields keep each event's value.
struct AnimationEventEdit final {
  std::optional<std::string> name;
  std::optional<double> frame;
  std::optional<std::int32_t> integer;
  std::optional<double> number;
  std::optional<std::string> text;
};

// Keyed channels in source frames. Each track's owner is a binding slot: the stable ID of the
// object it was captured from. References make the source relative (it came from an Additive
// layer); without them its values are absolute.
struct AnimationSource final {
  Uuid id;
  std::string name;
  double capture_fps{30.0};
  // The nominal range [a, b] in source frames: first and last key by default.
  double range_start{};
  double range_end{};
  std::vector<AnimationTrack> tracks;
  std::vector<AnimationLayerReference> references;
  // Drawing Layer exposures, one entry per layer; Base sources only.
  std::vector<AnimationSourceSheet> sheets;
  // Action metadata (docs/plans/game-character-runtime.md, GAME-003), never animated (owner
  // decision D5). `character` is the root object of the character this source is an Action of;
  // empty when it is no character's Action. `loop` marks an Action that plays on repeat.
  std::optional<Uuid> character;
  bool loop{};
  // GAME-031: events in source frames, ordered by frame (equal frames keep their order).
  std::vector<AnimationEvent> events;
  friend bool operator==(const AnimationSource&, const AnimationSource&) = default;
};

// One source slot bound to the object it moves.
struct AnimationClipBinding final {
  Uuid slot;
  Uuid target;
  friend bool operator==(const AnimationClipBinding&, const AnimationClipBinding&) = default;
};

// A placed source. Timing is in scene frames, the same unit as keys, so an FPS change retimes
// clips exactly as it retimes keys. Mapping and coverage are separate: source time is
// u = cycle_start + (f - origin) * r with r = (cycle_end - cycle_start) / cycle_length, and the
// clip covers [start, end).
struct AnimationClip final {
  Uuid id;
  Uuid source;
  // The animation layer it plays on; empty for Base.
  std::optional<Uuid> layer;
  // The object whose lane shows the clip: the nearest object holding every bound target.
  Uuid root;
  std::vector<AnimationClipBinding> bindings;
  // IDs inside the source's property addresses and reference values that are not bound objects
  // and differ on the targets: a copied or another character's constraint tags, poses, custom
  // properties and path points. Slot ID to target ID; an ID listed nowhere is the same on both.
  std::vector<AnimationClipBinding> embedded;
  // Plays the source through this Retarget Map (retarget_map.hpp) instead of slot bindings;
  // its bindings then bind every target object to itself.
  std::optional<Uuid> retarget_map;
  // How the root travels; empty takes the map's default (a retargeted clip) or Absolute.
  std::optional<RootMotion> root_motion;
  double cycle_start{};
  double cycle_end{};
  double origin{};
  double cycle_length{};
  double start{};
  double end{1.0};
  bool repeat{};
  AnimationClipPolicy before{AnimationClipPolicy::none};
  AnimationClipPolicy after{AnimationClipPolicy::none};
  // Fade lengths in scene frames, at most the coverage length; keyable through their controls.
  double blend_in{};
  double blend_out{};
  friend bool operator==(const AnimationClip&, const AnimationClip&) = default;
};

// True when this clip can hold the channel: anything keyable on Base, the layer channels on a layer.
[[nodiscard]] constexpr bool animation_clip_holds_channel(const AnimationClip& clip, std::string_view property) noexcept {
  return clip.layer ? animation_layer_channel_supported(property) : animation_clip_channel_supported(property);
}

// A clip's editable timing. Move, trim, stretch and Repeat are edits of these, never animated.
struct AnimationClipTiming final {
  double cycle_start{};
  double cycle_end{};
  double origin{};
  double cycle_length{};
  double start{};
  double end{1.0};
  bool repeat{};
  AnimationClipPolicy before{AnimationClipPolicy::none};
  AnimationClipPolicy after{AnimationClipPolicy::none};
  friend bool operator==(const AnimationClipTiming&, const AnimationClipTiming&) = default;
};
[[nodiscard]] AnimationClipTiming animation_clip_timing(const AnimationClip&) noexcept;
void set_animation_clip_timing(AnimationClip&, const AnimationClipTiming&) noexcept;
// Moves the clip and its mapping by `frames`.
[[nodiscard]] AnimationClipTiming animation_clip_moved(const AnimationClipTiming&, double frames) noexcept;
// Repeat needs None on both sides, so switching it on sets them; switching it off leaves None.
[[nodiscard]] AnimationClipTiming animation_clip_repeated(const AnimationClipTiming&, bool repeat) noexcept;
// Scales cycle length and coverage about the clip's start; the source keys stay where they are.
[[nodiscard]] AnimationClipTiming animation_clip_stretched(const AnimationClipTiming&, double factor) noexcept;

struct AnimationClipLibrary final {
  std::vector<AnimationSource> sources;
  std::vector<AnimationClip> clips;
  std::vector<RetargetMap> maps;
  friend bool operator==(const AnimationClipLibrary&, const AnimationClipLibrary&) = default;
};

// Source frame for a scene frame. Without Repeat it is not clamped, so tracks extrapolate; with
// Repeat it wraps into [cycle_start, cycle_end).
[[nodiscard]] double animation_clip_source_time(const AnimationClip&, double frame) noexcept;
// Scene frame of a source frame in the first cycle; the inverse of the mapping without Repeat.
[[nodiscard]] double animation_clip_scene_time(const AnimationClip&, double source_frame) noexcept;
[[nodiscard]] constexpr bool animation_clip_covers(const AnimationClip& clip, double frame) noexcept {
  return frame >= clip.start && frame < clip.end;
}
// Timing a placement can hold: finite values, a non-empty coverage, and Repeat only with a cycle
// and None on both sides.
[[nodiscard]] bool animation_clip_timing_valid(const AnimationClip&) noexcept;

[[nodiscard]] const AnimationClipBinding* animation_clip_binding_for_target(const AnimationClip&, const Uuid& target) noexcept;
[[nodiscard]] const AnimationClipBinding* animation_clip_binding_for_slot(const AnimationClip&, const Uuid& slot) noexcept;
// The source track that drives `target`'s `property` through this clip; nullptr when none does.
// `property` is in target space: IDs inside it are mapped back to the source's slots.
[[nodiscard]] const AnimationTrack* animation_clip_channel_track(
    const AnimationSource&, const AnimationClip&, const Uuid& target, std::string_view property);
[[nodiscard]] const AnimationLayerReference* animation_source_reference(
    const AnimationSource&, const Uuid& slot, std::string_view property) noexcept;

// Which clip a container uses for a channel at a frame, in the fixed order of plan section 5:
// a clip covering the frame (earliest start, then ID), otherwise the nearest earlier clip with
// After = Inherit, then the nearest later one with Before = Inherit. nullptr leaves the
// container's own track, or nothing, to apply.
[[nodiscard]] const AnimationClip* animation_clip_resolving(
    const Document&, const std::optional<Uuid>& layer, const Uuid& target, std::string_view property, double frame);

// Blend In and Blend Out as they sample at a scene frame, limited to the coverage length.
[[nodiscard]] double animation_clip_blend_in_at(const Document&, const AnimationClip&, double frame);
[[nodiscard]] double animation_clip_blend_out_at(const Document&, const AnimationClip&, double frame);

// How clips mix on one channel of one container at a frame (plan section 5). Two covering clips
// crossfade across their overlap; one clip fades by Blend In/Out, or across an overlap with a clip
// moving the same objects without this channel. The remainder goes to what rules 2 to 4 give:
// `fallback` (rule 2's clip), otherwise the container's own keys or nothing.
struct AnimationClipMix final {
  const AnimationClip* first{};
  double first_weight{};
  const AnimationClip* second{};
  double second_weight{};
  const AnimationClip* fallback{};
  [[nodiscard]] double remainder() const noexcept { return 1.0 - first_weight - second_weight; }
  [[nodiscard]] bool empty() const noexcept { return !first && !fallback; }
};
[[nodiscard]] AnimationClipMix animation_clip_mix(
    const Document&, const std::optional<Uuid>& layer, const Uuid& target, std::string_view property, double frame);
// A clip's reference for a channel: stored on the source, otherwise its first key.
[[nodiscard]] std::optional<double> animation_clip_reference(
    const Document&, const AnimationClip&, const Uuid& target, std::string_view property);
// The clips' mixed result for a channel: absolute values, or Additive effects from each clip's
// reference (offsets, ratios for Scale: animation_layer_additive_effect); `rest` gives what the container holds without clips, in the same terms. nullopt when no clip applies.
[[nodiscard]] std::optional<double> animation_clip_mixed_value(
    const Document&, const std::optional<Uuid>& layer, const Uuid& target, std::string_view property, double frame,
    bool offsets, const std::function<double()>& rest);

// The channels outside the layer set (custom controls, Booleans, modes, colours, any other keyable
// property) only Base clips hold, mixed by value kind: numbers by weight, colours as their keys
// interpolate, Step values switch to whichever side weighs at least one half. `rest` gives Base
// without clips; nullopt when no clip applies.
[[nodiscard]] std::optional<AnimationValue> animation_clip_base_channel_value(
    const Document&, const Uuid& target, std::string_view property, double frame,
    const std::function<std::optional<AnimationValue>()>& rest);

// The source value a clip gives a channel at a scene frame; nullopt when its track is disabled,
// empty or not numeric.
[[nodiscard]] std::optional<double> animation_clip_channel_sample(
    const Document&, const AnimationClip&, const Uuid& target, std::string_view property, double frame);

// True when the channel follows the clip's Relative or In Place root motion (retarget_map.hpp).
[[nodiscard]] bool animation_clip_relative_root_channel(const Document&, const AnimationClip&, const Uuid& target,
                                                        std::string_view property);
// Where Relative root motion starts the channel: the clip's container just before the clip,
// without it (earlier clips and layers below included).
[[nodiscard]] std::optional<double> animation_clip_root_stand(const Document&, const AnimationClip&,
                                                              const Uuid& target, std::string_view property);

// True when a clip on this container could drive the channel at some frame.
[[nodiscard]] bool animation_clip_drives_channel(
    const Document&, const std::optional<Uuid>& layer, const Uuid& target, std::string_view property) noexcept;
// True when clips on this container drive the channel at every frame, so it can never be keyed there.
[[nodiscard]] bool animation_clip_drives_channel_always(
    const Document&, const std::optional<Uuid>& layer, const Uuid& target, std::string_view property);

// Why the record target cannot key this channel at `frame` because a clip plays it there; empty
// when no clip does, or when the source of that clip is being edited.
[[nodiscard]] std::string animation_clip_record_refusal(
    const Document&, const Uuid& owner, std::string_view property, double frame);
// As above, for edits whose frame is not known: refused only where clips drive every frame.
[[nodiscard]] std::string animation_clip_channel_refusal(
    const Document&, const Uuid& owner, std::string_view property);

// The clip whose source is being edited, from the Document's layer view; nullptr otherwise.
[[nodiscard]] const AnimationClip* animation_clip_source_edit(const Document&) noexcept;
// Edit Source shows the timeline in the edited clip's own frames, like a precomp: the source
// frame a scene frame plays, and the scene frame that plays a source frame (for a Repeat clip, the
// cycle nearest `near`). Both return the frame unchanged outside Edit Source.
[[nodiscard]] double animation_clip_edit_frame(const Document&, double scene_frame) noexcept;
[[nodiscard]] double animation_clip_scene_frame_for_edit(const Document&, double source_frame, double near) noexcept;
// Why a key cannot be recorded into the edited source for this channel at `frame`; empty when it can.
[[nodiscard]] std::string animation_clip_source_record_refusal(
    const Document&, const AnimationClip&, const Uuid& owner, std::string_view property, double frame);

// The channels of every clip on any container, each once: (target, property).
[[nodiscard]] std::vector<std::pair<Uuid, std::string>> animation_clip_channels(const Document&);
// The objects a clip moves, each once.
[[nodiscard]] std::vector<Uuid> animation_clip_targets(const AnimationClip&);
// Display name: the source name.
[[nodiscard]] std::string animation_clip_name(const Document&, const AnimationClip&);
// The source track with this ID, and the source holding it.
[[nodiscard]] const AnimationSource* animation_source_holding_track(const Document&, const Uuid& track) noexcept;

// Why placing or retiming these clips would leave three of them covering one channel at once on
// one container; empty when it would not. Overlap is a crossfade between two clips; a third is refused.
[[nodiscard]] std::string animation_clip_overlap_refusal(const Document&, const std::vector<Uuid>& changed);

// A retargeted clip's played source (animation_clip_played_source), computed beforehand.
struct AnimationPlayedSource final {
  Uuid clip;
  std::shared_ptr<const AnimationSource> source;
  friend bool operator==(const AnimationPlayedSource&, const AnimationPlayedSource&) = default;
};
using AnimationPlayedSources = std::vector<AnimationPlayedSource>;

// Appends each clip's tracks in scene frames, bound to their targets, for time-dependency scans:
// keys at mapped frames, slopes rescaled, and repeating extrapolation for Repeat. Retargeted
// clips list the tracks of their entry in `played`, or nothing.
void append_animation_clip_scene_tracks(const AnimationClipLibrary&, std::vector<AnimationTrack>& tracks,
                                        const AnimationPlayedSources& played = {});

// Actions (GAME-003): the sources assigned to a character, in storage order.
[[nodiscard]] std::vector<const AnimationSource*> animation_character_actions(const Document&, const Uuid& character);
// The characters that have Actions, each once, in the order of their first Action.
[[nodiscard]] std::vector<Uuid> animation_action_characters(const Document&);
// The default assignment of a source saved before Actions existed: the root of its first clip;
// empty when no clip places it.
[[nodiscard]] std::optional<Uuid> animation_source_default_character(const AnimationClipLibrary&, const Uuid& source);

// A frame range [start, end) in scene frames, for New Action from Range.
struct AnimationClipRange final {
  double start{};
  double end{};
};

// What Create Clip would capture from the selected objects on the current record target.
struct AnimationClipCapture final {
  Uuid root;
  std::optional<Uuid> layer;
  // Every object the clip binds: the selected objects and everything inside them.
  std::vector<Uuid> objects;
  std::vector<const AnimationTrack*> tracks;
  // Drawing Layers whose exposures go in (Base only).
  std::vector<Uuid> sheets;
  // Keyed tracks under the selection that stay where they are: on a layer, what the layer cannot
  // hold, Drawing Layer exposures included.
  std::vector<std::string> left_behind;
  std::string refusal;
};
// With `range`, only tracks that change inside it are captured, Drawing Layer exposures stay where
// they are (listed in left_behind), and only clips that play a captured channel in the range, or
// carry their motion into it through Inherit, refuse the capture.
[[nodiscard]] AnimationClipCapture animation_clip_capture(const Document&, const std::vector<Uuid>& selected,
                                                          const std::optional<AnimationClipRange>& range = std::nullopt);

// The keyed frames of a character for New Action from Keys: its first and last key, in scene frames,
// on the current record target (Base or the viewed layer), over the character and everything inside
// it. Keys at or inside its existing Actions and their clips are left out: they are the edge keys a
// made Action leaves behind, not new motion. Empty when no key is left.
struct AnimationKeySpan final {
  double first{};
  double last{};
  // Every keyed channel has the same value on the last key frame as on the first, as in a cycle.
  bool closes{};
};
[[nodiscard]] std::optional<AnimationKeySpan> animation_character_key_span(const Document&, const Uuid& character);

}  // namespace vecto::core
