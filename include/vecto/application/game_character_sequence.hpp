#pragma once
// GAME-033: Drawing Layers in a Game Character export (docs/features/game-character-export.md,
// "Drawing Layers"). A Drawing Layer becomes one slot. With several cels, or when an Action
// changes what it shows, the slot holds a sequence attachment: one frame per cel, rendered alone
// at rest into the atlas (identical pictures share one region), and each Action's exposures become
// a step track of the slot's sequence_frame channel (runtime/spec/format.md, "SEQN"). A layer
// with one cel that every Action leaves alone is a plain cutout.
#include "vecto/application/game_character_export.hpp"
#include "vecto/core/document.hpp"
#include "vecto_runtime_tools/conformance.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace vecto::core {
struct AnimationSource;
struct AnimationTrack;
struct EvaluatedScene;
}  // namespace vecto::core

namespace vecto::application {

// --- Planner hooks (game_character_plan.cpp) --------------------------------------------

// Planner::visit, after add_part made the Drawing Layer's part: records the layer's cels. Does
// nothing when the part was left out.
void plan_game_character_drawing_layer(const core::Document&, GameCharacterPlan&, const core::Uuid& layer);
// Planner::convert_track: the refusal of a keyed Drawing Layer channel the game cannot play, or
// empty when the track is no Drawing Layer's.
[[nodiscard]] std::string game_character_drawing_track_problem(const core::Document&, const GameCharacterPlan&,
                                                               const core::AnimationTrack&);
// DRAWKEYS: whether `track` is Show Drawing keys on a planned Drawing Layer. The planner leaves
// such a track to convert_game_character_exposures, which merges it into the layer's track.
[[nodiscard]] bool game_character_show_drawing_track(const GameCharacterPlan&, const core::AnimationTrack&);
// Planner::convert_action: the Action's exposures on each planned Drawing Layer become a step
// track; its Show Drawing keys on the layer (DRAWKEYS) pick the cel at the frames they hold a
// drawing, Follow Timing keys leave the exposures. Returns a refusal (plain sentence) or empty.
[[nodiscard]] std::string convert_game_character_exposures(const core::Document&, GameCharacterPlan&,
                                                           const core::AnimationSource&);
// Planner::run, after the Actions: each layer becomes a sequence or stays a cutout, and gets
// its row; refusals that need the whole plan (Rig Bindings, tweens at rest, timeline exposures).
void finish_game_character_drawing_layers(const core::Document&, GameCharacterPlan&,
                                          const std::set<std::string>& excluded);

// The planned Drawing Layer of `part`, or nullptr.
[[nodiscard]] const GameCharacterSequence* game_character_sequence_of(const GameCharacterPlan&, std::size_t part);

// --- Atlas hooks (game_character_atlas.cpp) --------------------------------------------

// While it lives, the rest document shows every cel of the planned Drawing Layers at once and
// each cel of a sequence is a temporary part (with a temporary row), so the atlas renders every
// cel alone as it renders cutouts. finish() turns those regions into atlas.sequences, shares the
// regions of identical pictures (repacking the page when it shared one) and removes the
// temporary parts and rows; a cel's refusal moves to its layer's row. The destructor restores
// the snapshot and plan if finish() did not run.
class GameCharacterCelStage final {
 public:
  GameCharacterCelStage(GameCharacterSnapshot&, GameCharacterPlan&);
  ~GameCharacterCelStage();
  GameCharacterCelStage(const GameCharacterCelStage&) = delete;
  GameCharacterCelStage& operator=(const GameCharacterCelStage&) = delete;
  void finish(GameCharacterAtlas&);

 private:
  void restore() noexcept;

  GameCharacterSnapshot& snapshot_;
  GameCharacterPlan& plan_;
  core::Document rest_;          // the rest document as captured
  std::size_t parts_{};          // plan parts before the temporary ones
  std::size_t rows_{};           // plan rows before the temporary ones
  // Per staged sequence: its index in plan.sequences, its first temporary part and its layer
  // row before the atlas ran.
  struct Staged final {
    std::size_t sequence{};
    std::size_t first_part{};
    GameCharacterRow row;
  };
  std::vector<Staged> staged_;
  bool active_{};
};

// The sequence of a part in the atlas, or nullptr.
[[nodiscard]] const GameCharacterSequenceAtlas* game_character_sequence_atlas_of(const GameCharacterAtlas&,
                                                                                 std::size_t part);

// --- Conformance hooks (game_character_conformance.cpp) ---------------------------------

// ReferenceBuilder::add_action: the Action's exposures play on each planned Drawing Layer of
// `document` (Action frame = timeline frame); a layer the Action carries no exposures for holds
// its rest cel, as the game does.
void apply_game_character_exposures(core::Document& document, const GameCharacterPlan&, const core::AnimationSource&);

// Rest corners of every frame of a sequence slot (document world space), measured once on the
// rest document.
struct GameCharacterSequenceRest final {
  std::size_t part{};
  std::vector<std::optional<std::array<core::Point, 4>>> frames;  // per cel; nullopt: draws nothing
  core::AffineTransform from_rest{};  // the layer's rest world matrix, inverted
};
[[nodiscard]] std::vector<GameCharacterSequenceRest> measure_game_character_sequences(
    const core::Document& rest, const GameCharacterPlan&, const GameCharacterAtlas&);
// ReferenceBuilder::run: the sequence slots of the reference ("sequence_slots").
void add_game_character_sequence_slots(const GameCharacterPlan&, const GameCharacterAtlas&,
                                       vecto_runtime::tools::Reference&);
// ReferenceBuilder::pose_of: the corners row of sequence slot `part` (the shown cel's quad, in
// character space, or nullopt) and, once per pose, the "cels" entries: which cel Vecto's
// evaluated scene draws for each sequence slot.
[[nodiscard]] std::optional<std::array<double, 8>> game_character_sequence_corners(
    const core::Document&, const core::EvaluatedScene&, const GameCharacterPlan&,
    const std::vector<GameCharacterSequenceRest>&, std::size_t part, const core::AffineTransform& character);
void add_game_character_sequence_cels(const core::Document&, const core::EvaluatedScene&, const GameCharacterPlan&,
                                      const GameCharacterAtlas&, vecto_runtime::tools::ReferencePose&);

}  // namespace vecto::application
