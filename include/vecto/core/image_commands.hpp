#pragma once
// Image commands: placing and replacing images and video, native size, recording cleanup, original
// retention, decoded image and video frame publishing, and the appearance probe renderer.
#include "vecto/core/editor_types.hpp"
#include "vecto/core/audio_fx.hpp"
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
#include "vecto/core/render_pass_placement.hpp"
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
struct AudioEffectCopy final {
  AudioEffect effect;
  std::vector<AnimationTrack> tracks;
};

// Owned by Editor as `images`; borrows the owning Editor, which outlives it.
class ImageCommands final {
 public:
  explicit ImageCommands(EditorCore& editor) noexcept : editor_(editor) {}
  ImageCommands(const ImageCommands&) = delete;
  ImageCommands& operator=(const ImageCommands&) = delete;
  // `reference` (Place Reference, Stage 12a): each placed root becomes a selection-locked
  // Guide at half opacity, moved to the bottom of the artboard. `render_passes`: multichannel
  // EXRs Place detected (PASS-001), each built as a Render Passes group in the same step.
  ActionResult place_images(std::vector<ImageIntent>, CreationMode, bool reference = false);
  ActionResult place_images(std::vector<ImageIntent>, CreationMode, bool reference,
                            std::vector<RenderPassPlacement> render_passes);
  [[nodiscard]] bool can_retain_sources(const std::vector<ImageIntent>&) const;
  ActionResult replace_images(std::vector<ImageIntent>, std::string label = "Update Image");
  ActionResult reset_image_native_size();
  [[nodiscard]] std::vector<Uuid> audio_fx_owners() const;
  [[nodiscard]] const std::vector<AudioFxSelection>& selected_audio_fx() const noexcept;
  ActionResult select_audio_fx(std::vector<AudioFxSelection>);
  ActionResult add_audio_fx();
  ActionResult remove_audio_fx(const std::vector<Uuid>& owners);
  ActionResult remove_audio_chains(const std::vector<AudioFxSelection>&);
  ActionResult make_audio_fx_unique(const std::vector<AudioFxSelection>&);
  ActionResult rename_audio_fx(const AudioFxSelection&, std::string name);
  ActionResult add_audio_probes(const std::vector<Uuid>& owners);
  ActionResult remove_audio_probes(const std::vector<AudioProbeSelection>&);
  ActionResult rename_audio_probes(const std::vector<AudioProbeSelection>&, std::string name);
  ActionResult reorder_audio_probes(const std::vector<AudioProbeSelection>&, std::size_t position);
  ActionResult duplicate_audio_probes(const std::vector<AudioProbeSelection>&);
  ActionResult set_audio_curve(const std::vector<AudioProbeSelection>&, std::optional<Uuid> curve);
  ActionResult set_audio_beat_source(const std::vector<AudioProbeSelection>&, std::optional<Uuid> source);
  ActionResult set_audio_field_probe_position(const AudioFxSelection&, const Uuid& layer, std::int64_t position);
  ActionResult add_audio_field(const std::vector<AudioFxSelection>&, std::string parameter, const Uuid& field);
  ActionResult remove_audio_field(const AudioFxSelection&, const Uuid& layer);
  ActionResult transfer_audio_chain(const AudioFxSelection&, const Uuid& owner, const Uuid& before = {},
                                   bool copy = false, bool linked = false);
  ActionResult add_audio_effect(AudioEffectKind);
  ActionResult remove_audio_effects(const std::vector<AudioFxSelection>&);
  ActionResult duplicate_audio_effects(const std::vector<AudioFxSelection>&);
  [[nodiscard]] std::vector<AudioEffectCopy> copy_audio_effects(const std::vector<AudioFxSelection>&) const;
  ActionResult paste_audio_effects(const std::vector<AudioEffectCopy>&, const std::vector<Uuid>& owners,
                                  const Uuid& before = {});
  ActionResult move_audio_effects(const std::vector<AudioFxSelection>&, int direction);
  ActionResult reorder_audio_effect(const AudioFxSelection&, const Uuid& before = {});
  ActionResult transfer_audio_effect(const AudioFxSelection&, const AudioFxSelection& target,
                                    const Uuid& before = {}, bool copy = false);
  ActionResult edit_audio_fx(const std::vector<AnimationPropertyAddress>&,
                             const AnimationValue&, bool streaming = false);
  // Index into kAudioChorusPresets. One atomic authored edit, respecting keys/Auto Key.
  ActionResult apply_audio_chorus_preset(const std::vector<AudioFxSelection>&, std::size_t preset);
  ActionResult edit_recording_cleanup(RecordingCleanupEdit);
  void retain_image_original(const ImageIntent&);
  void publish_image(std::string key, std::shared_ptr<const ImagePixels> pixels);
  void video_frame_ready(const Uuid& image);
  // Frames changed on disk: cached timeline frames may show the old ones (PASS-002).
  void video_content_changed();
  void set_appearance_probe_renderer(AppearanceProbeRenderer renderer);
 private:
  friend class Editor;
  friend class EditorCore;
  EditorCore& editor_;
};

}  // namespace vecto::core
