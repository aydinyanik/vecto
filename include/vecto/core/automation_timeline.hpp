#pragma once
// API-016 timeline, keys and tracks over explicit IDs (docs/slices/API-016-timeline.md): the timeline
// state, a bounded describe of the tracks affecting explicit targets, transport, timeline settings,
// explicit-frame keys through Document::upsert_animation_key, and the desktop's key, track and clipboard
// commands with the explicit keys/tracks as their context. The caller's object and key selection never change.
#include "vecto/core/animation.hpp"
#include "vecto/core/animation_clips.hpp"
#include "vecto/core/animation_layers.hpp"
#include "vecto/core/animation_value.hpp"
#include "vecto/core/automation_commands.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
inline constexpr std::size_t kTimelineTargets = 16, kTimelineDescribedTracks = 128, kTimelineDescribedKeys = 1024,
                             kTimelineKeyValues = 64, kTimelineKeyRefs = 256, kTimelineTracks = 64;

struct TimelineStatus final {
  std::optional<LifecycleRefusal> refusal;
  std::int32_t frame{};
  bool playing{}, loop{}, auto_key{}, preview_enabled{};
  AnimationInterpolation default_interpolation{AnimationInterpolation::spline};
  TimelineIntent scene, preview;  // the active artboard's scene range and the effective preview range
  std::size_t selected_keys{};
  AutomationState state;
};

struct TimelineTrackDescription final {
  const AnimationTrack* track{};  // valid until the next document edit
  std::size_t described_keys{};   // keys[0, described_keys) are described
};
struct TimelineDescribeResult final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<TimelineTrackDescription> tracks;
  bool truncated{};
  AutomationState state;
};

enum class TimelineEditKind {
  seek, play, stop,                                                   // transport
  range, auto_key, interpolation, loop, preview, render_range_from_preview,  // settings
  key_set, key_delete, key_move, key_interpolation, key_tangents, key_retime,
  track_enable, track_delete, track_settings, paste,
  layer_add, layer_delete, layer_rename, layer_weight, layer_enabled, layer_record, layer_solo, layer_zero,
  layer_blend, layer_mask, layer_move, layer_merge,
  clip_create, clip_flatten, clip_delete, clip_rename, clip_edit_source, clip_timing, clip_split, clip_duplicate,
  clip_make_unique, clip_place, clip_apply, clip_root_motion,
  clip_assign, clip_set_loop, clip_create_from_range,  // Actions (GAME-003)
  event_add, event_edit, event_delete, event_from_markers  // Events of an Action (GAME-031)
};
struct TimelineKeyValue final {
  std::string owner, property;
  double frame{};
  AnimationValue value;
  std::optional<AnimationInterpolation> interpolation;
  std::string layer;  // Records through this animation layer; empty keeps the record target.
};
struct TimelineKeyRef final {
  std::string track, key;       // key ID, or empty with `frame`
  std::optional<double> frame;
};
struct TimelineEditRequest final {
  TimelineEditKind kind{TimelineEditKind::seek};
  std::int32_t frame{};                         // seek
  std::int32_t start{}, end{};                  // range, preview
  std::optional<double> fps, shutter_angle;     // range
  bool has_range{};                             // preview: start/end given
  bool enabled{};                               // auto_key, loop, preview, track_enable
  AnimationInterpolation interpolation{AnimationInterpolation::spline};  // interpolation, key_interpolation
  std::vector<TimelineKeyValue> values;         // key_set
  std::vector<TimelineKeyRef> keys;             // key_*, paste (key mode)
  std::vector<std::string> tracks;              // track_*, paste (track mode)
  std::int32_t frames{};                        // key_move
  bool duplicate{};                             // key_move, key_retime
  AnimationTangentMode tangent_mode{AnimationTangentMode::automatic};
  std::optional<double> incoming, outgoing, incoming_weight, outgoing_weight;  // key_tangents
  double pivot{}, scale{1}, offset{};           // key_retime
  AnimationTrackEdit track_edit;                // track_settings
  std::vector<std::string> to_tracks, to_owners;  // paste destinations (exactly one list)
  std::string layer;                            // layer_*: empty record/solo means Base / none
  std::vector<std::string> layers;              // layer_delete/weight/enabled/blend/zero: several at once
  std::string layer_root, layer_name;           // layer_add, layer_rename
  double layer_weight{1.0};                     // layer_weight
  AnimationLayerBlend layer_blend{AnimationLayerBlend::additive};  // layer_blend
  std::vector<AnimationLayerMaskEntry> layer_mask;  // layer_mask
  int layer_direction{1};                       // layer_move: +1 up, -1 down
  std::string clip;                             // clip_*: one clip; several in `clips`
  std::vector<std::string> clips;
  std::vector<std::string> clip_objects;        // clip_create: the objects whose keys go in
  std::string clip_name, clip_source, clip_layer;  // clip_rename; clip_place (empty layer: Base)
  std::optional<double> clip_frame;             // clip_split (default: the playhead), clip_place/clip_apply start
  // clip_apply: the character, explicit slot-to-object picks, Root Motion and a Retarget Map;
  // clip_root_motion: Root Motion (empty: the map's default).
  std::string clip_root;
  std::vector<AnimationClipBinding> clip_chosen;
  std::optional<RootMotion> clip_root_motion;
  std::string clip_retarget_map;
  std::optional<double> clip_offset;            // clip_duplicate: frames to move the copies; default after each
  // clip_timing, applied in this order: move, stretch, then the absolute values given.
  std::optional<double> clip_move, clip_stretch, clip_start, clip_end, clip_cycle_length;
  std::optional<bool> clip_repeat;
  std::optional<double> clip_blend_in, clip_blend_out;
  std::optional<AnimationClipPolicy> clip_before, clip_after;
  // Actions (GAME-003). clip_assign/clip_set_loop: the sources edited (`clip_source` alone is a
  // list of one); clip_assign: the character root, empty unassigns; clip_set_loop: Loop.
  // clip_create_from_range: the character, the range [start, end] and an optional `clip_name`; with
  // `clip_from_keys` the character's keyed frames instead of a range. `clip_new_loop` sets the new
  // Action's Loop (from keys: the default follows whether the last key frame repeats the first).
  std::vector<std::string> clip_sources;
  std::string clip_character;
  bool clip_loop{};
  double clip_range_start{}, clip_range_end{};
  bool clip_from_keys{};
  std::optional<bool> clip_new_loop;
  // Events (GAME-031). event_add/edit/delete: the source in `clip_source`; edit/delete: the events;
  // add/edit: the fields given (add needs a name and frame). event_from_markers: the clip in `clip`.
  std::vector<std::string> events;
  AnimationEventEdit event;
};
struct TimelineEditReceipt final {
  std::optional<LifecycleRefusal> refusal;
  std::vector<PropertyTargetRefusal> refused;
  std::vector<TrackKeyRef> keys;  // key_set: one per entry; move/retime/paste: the resulting keys
  std::vector<Uuid> tracks;       // paste: destination tracks
  std::optional<Uuid> layer;      // layer_add: the created layer
  std::vector<Uuid> clips;        // clip_create/split/duplicate/place/create_from_range: the created clips
  std::vector<Uuid> sources;      // clip_create_from_range: the new Action
  std::vector<Uuid> events;       // event_add/event_from_markers: the created events (GAME-031)
  bool committed{}, history_recorded{};
  std::string label;
  AutomationState state;
};
}  // namespace vecto::core
