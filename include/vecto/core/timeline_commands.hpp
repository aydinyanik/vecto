#pragma once
// Timeline commands: the current frame, playback and preview range, Auto Key and interpolation,
// keys and tracks, key retiming and transforms, the animation clipboard, visibility regions and
// keyframe commit feedback.
#include "vecto/core/editor_types.hpp"
#include "vecto/core/animation_key_tools.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/tool_session.hpp"
#include "vecto/core/timeline_session.hpp"
#include "vecto/core/pixel_selection.hpp"
#include "vecto/core/motion_audition.hpp"
#include "vecto/core/motion_path_range.hpp"
#include "vecto/core/keyframe_commit_feedback.hpp"
#include "vecto/core/visibility_ranges.hpp"
#include "vecto/core/editorial.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/shape_builder.hpp"
#include "vecto/geometry/pencil_fit.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {

// Owned by Editor as `timeline`; borrows the owning Editor, which outlives it.
class TimelineCommands final {
 public:
  explicit TimelineCommands(EditorCore& editor) noexcept : editor_(editor) {}
  TimelineCommands(const TimelineCommands&) = delete;
  TimelineCommands& operator=(const TimelineCommands&) = delete;
  ActionResult copy_animation_track(std::string_view property);
  ActionResult paste_animation_track(std::string_view property);
  ActionResult copy_timeline_animation(bool selected_keys);
  ActionResult paste_timeline_animation();
  [[nodiscard]] const std::optional<KeyframeCommitFeedback>&
  keyframe_commit_feedback() const noexcept;
  [[nodiscard]] bool can_undo_revision(std::uint64_t revision) const noexcept;
  ActionResult undo_revision(std::uint64_t revision);
  // Timeline commands edit existing visibility intent, regardless of Auto Key.
  // Numeric timing controls are commands, not animatable parameters.
  ActionResult select_visibility_region(const Uuid& owner, double frame);
  [[nodiscard]] double visibility_region_frame() const noexcept;
  ActionResult set_visibility_range(const std::vector<Uuid>& owners,
      std::optional<double> start, std::optional<double> end, Visibility value,
      bool streaming = false);
  ActionResult edit_visibility_region(const std::vector<Uuid>& owners, double frame,
       const VisibilityRegionEdit& edit, bool streaming = false);
  ActionResult edit_visibility_regions(const std::vector<VisibilityRegionChange>& changes,
      bool streaming = false);
  ActionResult set_visibility_strip_mode(const std::vector<Uuid>& owners, Visibility value);
  ActionResult stream_selected_key_tangents(AnimationTangentMode mode,
      std::optional<double> incoming = {}, std::optional<double> outgoing = {},
      std::optional<double> incoming_weight = {}, std::optional<double> outgoing_weight = {},
      std::optional<Point> incoming_control = {}, std::optional<Point> outgoing_control = {},
      bool symmetrize = false);
  ActionResult insert_timeline_key(const Uuid& track, double frame);
  ActionResult insert_curve_key(const Uuid& track, double frame);
  ActionResult stream_selected_key_value(double value);
  ActionResult stream_selected_key_transform(double frame_delta,
                                             double value_delta, bool duplicate = false);
  ActionResult begin_key_transaction(std::string label, const std::vector<TrackKeyRef>& targets = {});
  ActionResult set_selected_key_interpolation(AnimationInterpolation interpolation);
  ActionResult delete_selected_keys();
  ActionResult mirror_selected_keys();
  ActionResult evenly_space_selected_keys();
  ActionResult stream_selected_key_tool(AnimationKeyTool, const AnimationKeyToolOptions&);
  ActionResult move_selected_keys(std::int32_t frame_delta, bool duplicate = false);
  ActionResult select_timeline_key(TrackKeyRef key,
                                   SelectionGesture gesture = SelectionGesture::replace);
  ActionResult select_timeline_tracks(const std::vector<Uuid>& tracks);
  ActionResult select_timeline_track(const Uuid& track,
                                     SelectionGesture gesture = SelectionGesture::replace);
  ActionResult set_color_animation_hue_route(std::string_view property, ColorHueRoute route);
  ActionResult edit_animation_tracks(const std::vector<Uuid>&, const AnimationTrackEdit&, bool streaming = false);
  ActionResult set_animation_track_enabled(const Uuid& track, bool enabled);
  ActionResult delete_animation_tracks(const std::vector<Uuid>& tracks);
  ActionResult delete_animation_track(const Uuid& track);
  ActionResult clear_animation_tracks(std::string_view property);
  ActionResult clear_key(std::string_view property);
  ActionResult add_or_update_keys(const std::vector<std::string>& properties);
  ActionResult add_or_update_key(std::string_view property);
  ActionResult component_animation_command(const std::vector<AnimationPropertyAddress>&,
      ComponentKeyCommand, ColorHueRoute route = ColorHueRoute::shortest);
  ActionResult stream_selected_key_retime(const std::vector<AnimationTrackRetime>&, bool duplicate = false);
  ActionResult stream_selected_key_retime(double pivot, double scale, double offset, bool duplicate);
  ActionResult select_timeline_keys(const std::vector<TrackKeyRef>& keys,
                                    const std::vector<DrawingExposureRef>& exposures = {});
  ActionResult set_preview_playback(bool enabled) noexcept;
  ActionResult set_preview_range(std::int32_t start, std::int32_t end);
  [[nodiscard]] bool preview_playback() const noexcept;
  [[nodiscard]] TimelineIntent preview_timeline() const noexcept;
  ActionResult edit_timeline(double fps, std::int32_t playback_start,
                             std::int32_t playback_end,
                             std::optional<double> shutter_angle = std::nullopt);
  ActionResult advance_playback(std::uint32_t frames = 1);
  // Playback cache of the session document and active artboard.
  [[nodiscard]] PlaybackFrameKey playback_context() const;
  [[nodiscard]] std::shared_ptr<PlaybackSession> playback_session() const;
  void cache_playback_range(std::int32_t first, std::int32_t last);
  void cancel_playback_caching();
  void set_playback_range_scale(std::optional<double> scale);
  void service_playback_cache(std::int32_t first, std::int32_t last);
  ActionResult set_timeline_filter(TimelineFilter filter) noexcept;
  ActionResult set_default_interpolation(AnimationInterpolation interpolation) noexcept;
  ActionResult set_auto_key(bool enabled) noexcept;
  ActionResult set_loop_playback(bool loop) noexcept;
  ActionResult set_playing(bool playing);
  // Starts playback forward (direction > 0) or in reverse, stopping at `stop_frame`
  // when given instead of looping or running to the range end.
  ActionResult play(std::int32_t direction, std::optional<std::int32_t> stop_frame = std::nullopt);
  [[nodiscard]] std::int32_t playback_direction() const noexcept;
  // The nearest visible key frame before (direction < 0) or after the playhead,
  // on the transport's whole frames, as step_to_key moves to it.
  [[nodiscard]] std::optional<std::int32_t> key_frame(std::int32_t direction) const;
  ActionResult step_to_key(std::int32_t direction);
  ActionResult step_frame(std::int32_t delta);
  ActionResult finish_frame_scrub();
  ActionResult set_current_frame(std::int32_t frame, bool interactive = false);
  // The playhead on the frame axis the key and drawing views show: the edited clip's own frames in
  // Edit Source, scene frames otherwise. Setting it moves the scene playhead to the frame that
  // plays it (the nearest cycle of a Repeat clip), clamped to the playback range.
  ActionResult set_current_edit_frame(std::int32_t frame, bool interactive = false);
  // While paused, plays the audio of frames [first, end) once without moving the playhead.
  ActionResult audition_frames(std::int32_t first, std::int32_t end);
  [[nodiscard]] const AudioAudition& audio_audition() const noexcept;
  // Adds the marker to the active artboard, or replaces the one with its id.
  ActionResult set_marker(EditorialMarker marker);
  ActionResult delete_marker(const Uuid& marker);
  // Moves the playhead to the nearest marker start before (-1) or after (+1) it.
  ActionResult step_to_marker(std::int32_t direction);
  // Animation layers. Creating and editing are undoable document edits; the selected layer
  // and Solo are session state. The selected layer keys every edit to a channel it holds.
  ActionResult add_animation_layer(const Uuid& root, std::string name = {}, Uuid* created = nullptr);
  // The settings below edit every listed layer in one undo step, and refuse all of them if any
  // one cannot take the change.
  ActionResult delete_animation_layer(const std::vector<Uuid>& layers);
  ActionResult rename_animation_layer(const Uuid& layer, std::string name);
  ActionResult set_animation_layer_weight(const std::vector<Uuid>& layers, double weight);
  ActionResult set_animation_layer_enabled(const std::vector<Uuid>& layers, bool enabled);
  // Additive or Override. Keys at the playhead when Mode is keyed or Auto Key is on; otherwise
  // switching to Additive measures each channel from its first key.
  ActionResult set_animation_layer_blend(const std::vector<Uuid>& layers, AnimationLayerBlend blend);
  // Sets each Additive layer to contribute nothing at the current frame.
  ActionResult zero_animation_layer_key(const std::vector<Uuid>& layers);
  ActionResult delete_animation_layer(const Uuid& layer) { return delete_animation_layer(std::vector{layer}); }
  ActionResult set_animation_layer_weight(const Uuid& layer, double weight) {
    return set_animation_layer_weight(std::vector{layer}, weight);
  }
  ActionResult set_animation_layer_enabled(const Uuid& layer, bool enabled) {
    return set_animation_layer_enabled(std::vector{layer}, enabled);
  }
  ActionResult zero_animation_layer_key(const Uuid& layer) { return zero_animation_layer_key(std::vector{layer}); }
  ActionResult set_animation_layer_mask(const Uuid& layer, std::vector<AnimationLayerMaskEntry> mask);
  // -1 moves the layer down among the layers on its root, +1 up.
  ActionResult move_animation_layer(const Uuid& layer, int direction);
  // Folds the layer into the next layer down, or Base, keeping the result, and deletes it.
  ActionResult merge_animation_layer_down(const Uuid& layer);
  ActionResult set_record_layer(std::optional<Uuid> layer);
  ActionResult set_solo_layer(std::optional<Uuid> layer);
  ActionResult select_animation_layer(std::optional<Uuid> layer);
  // Several layer rows for Attributes multi-editing; the last one is the primary.
  ActionResult select_animation_layers(std::vector<Uuid> layers);
  // Animation clips (animation_clips.hpp). Create Clip moves every key of the selected objects
  // on the key target (on a layer, what it holds), with everything inside them, into a new source
  // placed as one clip. Flatten turns clips back into keys. All are undoable document edits.
  ActionResult create_animation_clip(const std::vector<Uuid>& objects, Uuid* created = nullptr);
  ActionResult flatten_animation_clips(const std::vector<Uuid>& clips);
  ActionResult delete_animation_clips(const std::vector<Uuid>& clips);
  ActionResult rename_animation_source(const Uuid& source, std::string name);
  // Actions (GAME-003): sources assigned to a character. Assignment and Loop are Action metadata,
  // never keyed (owner decision D5); each edit is one undo step over every listed source.
  // `character` empty unassigns.
  ActionResult assign_animation_sources(const std::vector<Uuid>& sources, std::optional<Uuid> character);
  ActionResult set_animation_sources_loop(const std::vector<Uuid>& sources, bool loop);
  // GAME-031: events of an Action, in source frames; never keyed (D5). Each edit is one undo step.
  // Add makes the event's ID; frames are clamped into the source's range. Edit sets the given
  // fields on every listed event. Events from Markers turns each ruler marker of the active
  // artboard inside the clip's coverage into an event of the clip's source at the marker's source
  // frame, named after the marker ("Event" when unnamed); the markers stay, and a marker matching
  // an event's name and frame already is skipped.
  ActionResult add_animation_event(const Uuid& source, AnimationEvent event, Uuid* created = nullptr);
  ActionResult edit_animation_events(const Uuid& source, const std::vector<Uuid>& events,
                                     const AnimationEventEdit& edit);
  ActionResult delete_animation_events(const Uuid& source, const std::vector<Uuid>& events);
  ActionResult animation_events_from_markers(const Uuid& clip, std::vector<Uuid>* created = nullptr);
  // New Action from Range (Document::create_animation_action_from_range); the new clip is selected.
  // `loop` sets the new Action's Loop in the same undo step.
  ActionResult create_action_from_range(const Uuid& character, double start, double end, std::string name = {},
                                        Uuid* created_source = nullptr, Uuid* created_clip = nullptr,
                                        std::optional<bool> loop = std::nullopt);
  // New Action from Keys: the character's keyed frames (animation_character_key_span). With Loop the
  // last key frame repeats the first, so the cycle ends just before it; without, the Action includes
  // it. Loop defaults to whether the last key frame matches the first.
  ActionResult create_action_from_keys(const Uuid& character, std::optional<bool> loop, std::string name = {},
                                       Uuid* created_source = nullptr, Uuid* created_clip = nullptr);
  // Edit Source opens the clip's source tracks in the key editors and sends keys on its channels
  // into the source; an empty clip goes Back. Session state.
  ActionResult edit_animation_source(std::optional<Uuid> clip);
  // Timing edits in one undo step; during a Clips drag, the stream form edits inside the open
  // transaction instead. Move and trim snap in the Clips view, not here.
  ActionResult set_animation_clip_timings(const std::vector<std::pair<Uuid, AnimationClipTiming>>& edits);
  ActionResult stream_animation_clip_timings(const std::vector<std::pair<Uuid, AnimationClipTiming>>& edits);
  // Blend In and Blend Out in frames on every listed clip; keys at the playhead when that setting
  // is keyed or Auto Key is on, otherwise sets it. Inside an open transaction it adds no undo step.
  ActionResult set_animation_clip_blend(const std::vector<Uuid>& clips, std::optional<double> blend_in,
                                        std::optional<double> blend_out);
  // Splits every listed clip that the frame lies inside.
  ActionResult split_animation_clips(const std::vector<Uuid>& clips, double frame);
  // Copies sharing the sources, moved by `offset` frames or placed right after each clip; selected.
  // Inside an open transaction (Alt-drag) it adds no undo step of its own.
  ActionResult duplicate_animation_clips(const std::vector<Uuid>& clips, std::optional<double> offset,
                                         std::vector<Uuid>* created = nullptr);
  ActionResult make_animation_clips_unique(const std::vector<Uuid>& clips);
  ActionResult place_animation_source(const Uuid& source, std::optional<Uuid> layer, double start,
                                      Uuid* created = nullptr);
  // Apply Clip: places `source` on the character `root` (Base or `layer`) at `start`, the playhead
  // by default, bound through its binding plan with `chosen` picks (animation_clip_binding.hpp), or
  // through `retarget_map` (retarget_map.hpp). `root_motion` overrides the map's default (Absolute
  // without a map). The object selection is left as it is; one undo step.
  ActionResult apply_animation_source(const Uuid& source, const Uuid& root, std::optional<Uuid> layer,
                                      std::optional<double> start, const std::vector<AnimationClipBinding>& chosen,
                                      std::optional<RootMotion> root_motion, std::optional<Uuid> retarget_map = {},
                                      Uuid* created = nullptr);
  // Apply Clip's Preview: the canvas and timeline show the clip placed as Apply would place it,
  // without changing the document or history, until any edit or end_animation_source_preview.
  // Returns the preview's token.
  ActionResult preview_animation_source(const Uuid& source, const Uuid& root, std::optional<Uuid> layer,
                                        std::optional<double> start, const std::vector<AnimationClipBinding>& chosen,
                                        std::optional<RootMotion> root_motion, std::optional<Uuid> retarget_map,
                                        std::uint64_t* token = nullptr);
  void end_animation_source_preview(std::uint64_t token);
  // Root Motion on every listed clip; empty takes the map's default. One undo step.
  ActionResult set_animation_clip_root_motion(const std::vector<Uuid>& clips, std::optional<RootMotion> motion);
  // Retarget Maps (retarget_map.hpp). Each edit is one undo step and changes every clip playing
  // through the map at once. Create starts without pairs; Suggest Pairs is the caller's preview.
  ActionResult create_retarget_map(const Uuid& source, const Uuid& target, Uuid* created = nullptr);
  ActionResult set_retarget_map(const RetargetMap& map);
  ActionResult remove_retarget_map(const Uuid& map);
  // Make Reverse Map: the other direction with the pairs swapped; refused when one exists.
  ActionResult make_reverse_retarget_map(const Uuid& map, Uuid* created = nullptr);
  ActionResult select_animation_clips(std::vector<Uuid> clips);
  [[nodiscard]] std::vector<Uuid> selected_animation_clips() const;
  [[nodiscard]] std::optional<Uuid> source_edit_clip() const noexcept;
  [[nodiscard]] std::optional<Uuid> record_layer() const noexcept;
  [[nodiscard]] std::optional<Uuid> solo_layer() const noexcept;
  [[nodiscard]] std::optional<Uuid> selected_animation_layer() const noexcept;
  [[nodiscard]] std::vector<Uuid> selected_animation_layers() const;
  // Layers whose root is on the active artboard and in the Timeline's scope.
  [[nodiscard]] std::vector<const AnimationLayer*> visible_animation_layers() const;
  [[nodiscard]] std::vector<const AnimationTrack*> visible_animation_tracks() const;
  [[nodiscard]] const TimelineSelection& timeline_selection() const noexcept;
  [[nodiscard]] TimelineFilter timeline_filter() const noexcept;
  [[nodiscard]] AnimationInterpolation default_interpolation() const noexcept;
  [[nodiscard]] bool auto_key() const noexcept;
  [[nodiscard]] bool loop_playback() const noexcept;
  [[nodiscard]] bool playing() const noexcept;
  [[nodiscard]] const TimelineIntent& active_timeline() const noexcept;
  [[nodiscard]] std::int32_t current_frame() const noexcept;
  [[nodiscard]] std::int32_t current_edit_frame() const noexcept;
  // The scene frame that plays `frame` of that axis, clamped to the playback range.
  [[nodiscard]] std::int32_t scene_frame_for_edit(std::int32_t frame) const noexcept;
 private:
  friend class Editor;
  friend class EditorCore;
  EditorCore& editor_;
};

}  // namespace vecto::core
