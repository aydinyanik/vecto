#pragma once
// Artboard commands: creating, ordering, resizing and deleting artboards, their settings, backgrounds,
// output presets and render-settings history, and artboard compositions (placed artboards).
#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/artboard_composition.hpp"
#include "vecto/core/document_intents.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace vecto::core {

// Owned by Editor as `artboards`; borrows the owning Editor, which outlives it.
struct ImageIntent;
// One generated voice-over: an editorial audio clip (prepared from its WAV file) for `shot`,
// starting at `start_seconds` on the board, made from `source` (shot_voice_source).
struct ShotVoiceClip final {
  Uuid shot;
  std::shared_ptr<const ImageIntent> clip;
  double start_seconds{};
  std::string source;
};
struct ShotEdit final {
  std::optional<std::string> name;
  std::optional<std::string> action;
  std::optional<std::string> dialogue;
  std::optional<ShotDetails> details;
  std::optional<std::string> voice;  // a voice id (storyboard_voice.hpp) or empty for none
  std::optional<double> start_seconds;
  std::optional<double> length_seconds;
};

class ArtboardCommands final {
 public:
  explicit ArtboardCommands(EditorCore& editor) noexcept : editor_(editor) {}
  ArtboardCommands(const ArtboardCommands&) = delete;
  ArtboardCommands& operator=(const ArtboardCommands&) = delete;
  ActionResult create_artboard(Uuid id = make_uuid_v7());
  // `index` moves the copy to that artboard position in the same undo step (Alt-drag).
  ActionResult duplicate_artboard(const Uuid& source, Uuid id = make_uuid_v7(),
                                  std::optional<std::size_t> index = std::nullopt);
  ActionResult activate_artboard(const Uuid& id);
  ActionResult rename_artboard(const Uuid& id, std::string name);
  ActionResult apply_output_preset(const Uuid& artboard, RasterExportPreset);
  ActionResult apply_output_presets(const std::vector<Uuid>& artboards, RasterExportPreset);
  ActionResult apply_render_settings(const ArtboardIntent&);
  ActionResult apply_render_settings(const std::vector<ArtboardIntent>&);
  // Copies the active artboard's preview range once into its Start/End (the active render
  // setting's Timeline Range) and its Custom frames, every frame. Later preview edits leave
  // both alone. Render Settings undo.
  ActionResult set_render_range_to_preview();
  // The project's "don't ask again" answer to the image-sequence overwrite confirmation.
  ActionResult set_overwrite_sequences_without_asking(bool);
  ActionResult undo_render_settings();
  ActionResult redo_render_settings();
  [[nodiscard]] std::size_t render_settings_undo_size() const noexcept;
  [[nodiscard]] std::size_t render_settings_redo_size() const noexcept;
  ActionResult set_artboard_background(const Uuid&, std::optional<Color>, std::optional<bool> transparent);
  // Seamless edges of the artboard (procedural-materials.md section 7); one undo step.
  ActionResult set_artboard_seamless(const Uuid&, ArtboardSeamless);
  // Shared base/active-track/Auto Key edit, atomic across selected artboards.
  ActionResult edit_audio_output(const std::vector<AnimationPropertyAddress>&, const AnimationValue&, bool streaming = false);
  ActionResult begin_artboard_background_edit(const Uuid&);
  [[nodiscard]] bool artboard_background_edit_active(const Uuid&) const noexcept;
  ActionResult reorder_artboard(const Uuid& id, std::size_t index);
  // The artboard grid (artboard_grid.hpp, artboard_grid_editor.cpp). Artboards per row;
  // one undo step.
  ActionResult set_artboard_columns(std::int32_t columns);
  // Moves `ids` (kept in their list order) to grid position `index` of the resulting
  // order, as a canvas drag does; the other artboards close up. One undo step.
  ActionResult move_artboards(const std::vector<Uuid>& ids, std::size_t index);
  ActionResult resize_artboard(const Uuid& id, double width, double height, ResizeAnchor anchor);
  // Edit › Resize Artboard: the artboard takes the selection box of `objects` at the current
  // frame, or of everything it shows when `objects` is empty. The artwork stays on the canvas.
  ActionResult fit_artboard(const Uuid& id, const std::vector<Uuid>& objects);
  ActionResult fit_artboard_to_selection();  // the artboard holding the selection
  ActionResult fit_artboard_to_all();        // the active artboard
  ActionResult apply_artboard_settings(const ArtboardIntent&, ResizeAnchor = ResizeAnchor::center,
                                      bool resize_artwork = false);
  ActionResult delete_artboard(const Uuid& id);
  ActionResult place_artboard(const Uuid& source, CreationMode mode = CreationMode::normal);
  // Places `source` as an Artboard Instance at an exact hierarchy position (Object Manager
  // Alt-drag), timed like Place Artboard. Selects the placement. One undo step.
  ActionResult place_artboard_at(const Uuid& source, const HierarchyTarget& target);
  ActionResult create_artboard_from_selection(std::string name);
  ActionResult open_artboard(const Uuid& placement);
  ActionResult make_artboard_unique(const Uuid& placement);
  ActionResult set_composition_sources(const std::vector<Uuid>& placements, const Uuid& source);
  ActionResult stream_composition_timing(const std::vector<CompositionTimingEdit>& edits);
  // Storyboard (painting-and-animation Stage 12b, storyboard_editor.cpp). A board's shots
  // are its top-level Artboard Instances, ordered by Parent In.
  [[nodiscard]] std::vector<Uuid> storyboard_shots(const Uuid& board) const;
  // Plays the shots in `order` (each once) end to end from the earliest Parent In, each
  // keeping its length and its content. One undo step.
  ActionResult reorder_shots(const Uuid& board, const std::vector<Uuid>& order);
  // Changes any of a shot's name, text, details and timing as one undo step ("Edit Shot").
  // A new start moves the cut with the shot before it (that shot ends there instead);
  // a new length moves the later shots by the change (ripple).
  ActionResult edit_shot(const Uuid& shot, const ShotEdit& edit);
  // Several shots' edits as one undo step ("Edit Shots"), applied in order; all or none.
  ActionResult edit_shots(const std::vector<std::pair<Uuid, ShotEdit>>& edits);
  // Places each of `sources` on `board` as a new shot lasting its source's playback
  // range, inserted at shot position `index` (clamped); the shots then play end to end.
  // Selects the new shots. One undo step.
  ActionResult add_shots(const Uuid& board, const std::vector<Uuid>& sources, std::size_t index);
  // Creates artboard `artboard` ("Shot N", the board's settings, the length of the shot
  // before it or 3 seconds) and adds it as a shot at `index`. One undo step.
  ActionResult new_shot(const Uuid& board, std::size_t index, Uuid artboard = make_uuid_v7());
  // Storyboard voice-over (storyboard_voice_editor.cpp). Each clip replaces its shot's previous
  // voice clip (kept when another shot also links it), goes into the board's Voice-Over group and
  // is linked from the shot with its source fingerprint. All or none; one undo step ("Generate Voice").
  ActionResult apply_shot_voices(const Uuid& board, const std::vector<ShotVoiceClip>& clips);
 private:
  // Moves each shot's voice clip by its shot's change of start since `before`; no history.
  ActionResult follow_voice_clips(const Document& before);
  // Lays out `order` end to end from `start` seconds; no history (the caller records it).
  ActionResult lay_out_shots(const std::vector<Uuid>& order, double start);
  // add_shots without the history step (new_shot shares it).
  ActionResult insert_shots(const Uuid& board, const std::vector<Uuid>& sources, std::size_t index);
  // edit_shot without the history step; the caller restores the document on failure.
  ActionResult apply_shot_edit(const Uuid& shot, const ShotEdit& edit);
  friend class Editor;
  friend class EditorCore;
  ActionResult navigate_render_settings_history(bool redo);
  ActionResult replace_render_settings(const std::vector<ArtboardIntent>&, bool record);
  EditorCore& editor_;
};

}  // namespace vecto::core
