#pragma once
// Timeline and playback session state owned by the Editor: the current frame,
// transport, keying defaults, timeline selection and clipboards. Session state,
// never serialized as document intent.
#include "vecto/core/editor_types.hpp"
#include "vecto/core/keyframe_commit_feedback.hpp"
#include "vecto/core/motion_path_range.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace vecto::core {

struct MotionAuditionState;

// Audio-only audition: monitors play [start, start + length) scene seconds once per serial.
struct AudioAudition final {
  double start{}, length{};
  std::uint64_t serial{};
};

struct TimelineSession final {
  std::int32_t current_frame{};
  bool playing{};
  // Transport direction (+1 forward, -1 reverse) and the frame where playback
  // stops (Play to Next/Previous Key). set_playing resets both.
  std::int32_t playback_direction{1};
  std::optional<std::int32_t> playback_stop_frame;
  bool loop_playback{true};
  bool auto_key{};
  // The selected animation layer, which receives keys for its channels, and audition. Mirrored
  // onto the Document for keying and sampling (EditorCore::sync_animation_layer_view).
  std::optional<Uuid> record_layer;
  std::optional<Uuid> solo_layer;
  // The clip whose source Edit Source opened in the key editors; Back clears it. Mirrored onto the
  // Document like the selected layer.
  std::optional<Uuid> source_clip;
  bool preview_playback{};
  Uuid preview_artboard;
  std::optional<TimelineIntent> preview_range;
  std::vector<std::pair<Uuid, AffineTransform>> onion_trace;
  // The Drawing Layer whose Tween bar is open (editor state, never saved).
  std::optional<Uuid> tween_bar;
  bool tween_match_lines{true};
  std::optional<DrawingTween> tween_clipboard;
  AnimationInterpolation default_interpolation{AnimationInterpolation::spline};
  TimelineFilter timeline_filter{TimelineFilter::selection};
  TimelineSelection timeline_selection;
  std::optional<AnimationTrack> animation_track_clipboard;
  std::vector<AnimationTrack> timeline_clipboard;
  bool timeline_clipboard_keys{};
  std::shared_ptr<MotionAuditionState> motion_audition;
  AudioAudition audio_audition;
  std::optional<MotionPathRange> motion_path_range;
  std::optional<KeyframeCommitFeedback> keyframe_commit_feedback;
};

}  // namespace vecto::core
