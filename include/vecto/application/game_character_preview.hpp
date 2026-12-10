#pragma once
// GAME-041: the Game Preview of the Export Game Character window (docs/plans/game-character-runtime.md,
// GAME-041). The runtime core poses the exported binary in memory, frame by frame, and every render
// vertex is compared with Vecto's own evaluation of that frame (the conformance reference the export
// built): the drift. Vecto's own evaluated picture of each frame is kept as well (Show: Vecto).
// Nothing here is saved, keyed or written to disk.
#include "vecto/core/document_value_types.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace vecto::core {
struct EvaluatedScene;
}  // namespace vecto::core

namespace vecto_runtime::tools {
struct Reference;  // GAME-042
}  // namespace vecto_runtime::tools

namespace vecto::application {

struct GameCharacterExport;
struct GameCharacterSnapshot;
struct GameCharacterPlan;   // GAME-042
struct GameCharacterAtlas;  // GAME-042

// The data set that moves the meshes: Live Mesh (the solve) or Corrections (the fitted shapes).
enum class GameCharacterPreviewMode : std::uint8_t { live_mesh, corrections };

// Vecto's evaluated pictures of the character, collected while the export evaluates every frame.
struct GameCharacterPreviewScenes;
// Editor thread, before the export: makes `snapshot`'s export keep Vecto's picture of the rest pose
// and of every Action frame, the character's own items only. Pass the result to the preview.
[[nodiscard]] std::shared_ptr<GameCharacterPreviewScenes> collect_game_character_preview_scenes(
    GameCharacterSnapshot& snapshot);

// The largest drift of one pose, and where: the part (slot) and its vertex (a cutout's corner 0-3).
struct GameCharacterPreviewDrift final {
  double drift{};
  std::string part;
  std::uint32_t vertex{};
  double frame{};
  bool measured{};  // false: the pose has no vertex to compare
};

struct GameCharacterPreviewAction final {
  std::string name;
  double frame_rate{24};
  std::uint32_t frames{};  // whole frames compared: 0 .. frames - 1
  bool loop{};
};

// One posed frame, ready to draw: the runtime's buffers in character space and the drift of each
// vertex (negative: not compared).
struct GameCharacterPreviewPicture final {
  std::vector<float> vertices;  // x, y, u, v, r, g, b, a per vertex (character space, page UV, straight tint)
  std::vector<std::uint32_t> indices;
  struct Draw final {
    std::uint32_t page{}, blend{}, first_index{}, index_count{};
  };
  std::vector<Draw> draws;
  std::vector<float> drift;
  GameCharacterPreviewDrift largest;
  // Vecto's own picture of the same frame (world space), the character only; empty when not kept.
  std::shared_ptr<const core::EvaluatedScene> scene;
  core::AffineTransform world_to_character{};
  // GAME-042, a blend's frame: the share of the Action blended to (0 before the switch, 1 after the
  // crossfade), and whether the frame lies inside the crossfade.
  double blend_share{};
  bool crossfade{};
};

// GAME-042: the Game Preview's blend. `from` plays one cycle, then `to` starts as the mixer's queue
// starts it (Mixer::queue), crossfading over `mix` seconds; indices into actions().
struct GameCharacterPreviewBlend final {
  std::size_t from{};
  std::size_t to{};
  double mix{0.2};
  friend bool operator==(const GameCharacterPreviewBlend&, const GameCharacterPreviewBlend&) = default;
};

// GAME-042: Vecto's own crossfade of a blend (game_character_queue_reference), built on a worker from
// a fresh snapshot of the unchanged document, with Vecto's picture of each crossfade frame.
struct GameCharacterCrossfade final {
  std::shared_ptr<const vecto_runtime::tools::Reference> reference;  // null: not built (see failure)
  std::shared_ptr<GameCharacterPreviewScenes> scenes;
  std::string failure;
};

// GAME-042: a blend's timeline, in frames of `from`'s frame rate: one cycle of `from`, then one of `to`.
struct GameCharacterPreviewTransition final {
  std::uint32_t frames{1};  // whole frames: 0 .. frames - 1
  double frame_rate{24};
  double switch_frame{};   // where `to` starts: `from`'s duration
  double crossfade_end{};  // switch_frame plus the mix
  bool loop{};             // `to` loops: the timeline plays on repeat
};

struct GameCharacterPreviewPage final {
  std::uint32_t width{}, height{};
  std::shared_ptr<const std::vector<std::uint8_t>> rgba8;  // top-down
};

class GameCharacterPreview final {
 public:
  ~GameCharacterPreview();
  GameCharacterPreview(const GameCharacterPreview&) = delete;
  GameCharacterPreview& operator=(const GameCharacterPreview&) = delete;

  // Worker thread: from an export that wrote files and kept its reference. Measures the drift of
  // every Action frame in every data set the file holds. Throws std::runtime_error when the runtime
  // rejects the file or the export has no reference.
  [[nodiscard]] static std::shared_ptr<GameCharacterPreview> build(const GameCharacterExport&,
                                                                   std::shared_ptr<GameCharacterPreviewScenes> scenes,
                                                                   std::stop_token stop = {});

  // The data sets the exported file holds (a file without meshes: Live Mesh alone).
  [[nodiscard]] const std::vector<GameCharacterPreviewMode>& modes() const noexcept;
  [[nodiscard]] bool has_mode(GameCharacterPreviewMode) const noexcept;
  [[nodiscard]] const std::vector<GameCharacterPreviewAction>& actions() const noexcept;
  [[nodiscard]] double tolerance() const noexcept;  // the character's Tolerance, in units
  [[nodiscard]] bool premultiplied() const noexcept;
  [[nodiscard]] const std::vector<GameCharacterPreviewPage>& pages() const noexcept;
  [[nodiscard]] core::Rect rest_bounds() const noexcept;  // character space

  // The largest drift at each frame of an Action (`action` indexes actions()), and over it.
  [[nodiscard]] const std::vector<GameCharacterPreviewDrift>& frame_drift(GameCharacterPreviewMode,
                                                                           std::size_t action) const;
  [[nodiscard]] GameCharacterPreviewDrift action_drift(GameCharacterPreviewMode, std::size_t action) const;

  // UI thread after the hand-off (not thread-safe): the runtime's pose of `frame` of the Action, or of
  // the rest pose when `action` is empty. Stateful constraints step forward from frame 0 as the runtime
  // check does, so a frame shows exactly the pose the drift was measured on.
  [[nodiscard]] GameCharacterPreviewPicture picture(GameCharacterPreviewMode, std::optional<std::size_t> action,
                                                    std::uint32_t frame);

  // GAME-042 ----------------------------------------------------------------------------------------
  // The exported plan and atlas, for Vecto's crossfade of a blend (game_character_queue_reference).
  [[nodiscard]] const GameCharacterPlan& plan() const noexcept;
  [[nodiscard]] const GameCharacterAtlas& atlas() const noexcept;
  [[nodiscard]] GameCharacterPreviewTransition transition(const GameCharacterPreviewBlend&) const;
  // The mixer's share of `to` at a frame of the blend (its crossfade's smoothstep).
  [[nodiscard]] double blend_share(const GameCharacterPreviewBlend&, double frame) const;
  // Vecto's crossfade of `blend` and its pictures (collected on the snapshot it was built from), or
  // why it could not be built. Replaces the one kept; a frame inside the crossfade is compared with it.
  void set_crossfade_reference(const GameCharacterPreviewBlend&, std::shared_ptr<const GameCharacterCrossfade>);
  // The kept crossfade of `blend`; null while none is kept for it.
  [[nodiscard]] std::shared_ptr<const GameCharacterCrossfade> crossfade_reference(const GameCharacterPreviewBlend&) const;
  // UI thread (not thread-safe): the runtime's pose at `frame` of the blend. The instance's mixer
  // plays `from` and queues `to` with the mix, then advances one frame at a time from frame 0, as a
  // game does. Drift is measured against Vecto's frame of `from` before the switch, Vecto's crossfade
  // inside it (when kept) and Vecto's frame of `to` after it.
  [[nodiscard]] GameCharacterPreviewPicture blend_picture(GameCharacterPreviewMode, const GameCharacterPreviewBlend&,
                                                          std::uint32_t frame);

 private:
  GameCharacterPreview();
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// GAME-042, worker thread: Vecto's crossfade of `blend` for `preview` from `snapshot` (captured on the
// editor thread from the document the preview shows). Reads only the preview's plan, atlas and
// Actions. A crossfade that cannot be built carries the reason; null when cancelled or `blend` has
// no crossfade (Mix 0).
[[nodiscard]] std::shared_ptr<const GameCharacterCrossfade> build_game_character_crossfade(
    GameCharacterSnapshot snapshot, const GameCharacterPreview& preview, const GameCharacterPreviewBlend& blend,
    std::stop_token stop = {});

// PREVIEW-POLISH, the Game Preview's Skin: the captured copies of the document in `snapshot` show
// `skin` (a Skin id of the character, or empty for None) as Active Skin, so the export, Vecto's
// pictures and the drift all show it. The document itself is unchanged. An Action that keys Active
// Skin still decides while it plays, in Vecto and in the game alike.
void set_game_character_preview_skin(GameCharacterSnapshot& snapshot, const core::Uuid& skin);

}  // namespace vecto::application
