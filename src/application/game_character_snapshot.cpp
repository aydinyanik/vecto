// GAME-004: the editor-thread capture of a Game Character export. The rest pose is the
// captured document without its animation: base keys, animation layers and clips are
// removed from the private copy, so every property shows its authored base value.
#include "vecto/application/game_character_export.hpp"

#include "vecto/application/game_character_shared_atlas.hpp"  // GAME-044
#include "output_capture.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

#include <stdexcept>

namespace vecto::application {
namespace {

void remove_animation(core::Document& document) {
  std::vector<core::Uuid> clips;
  for (const auto& clip : document.animation_clips()) clips.push_back(clip.id);
  for (const auto& clip : clips) (void)document.delete_animation_clip(clip);
  std::vector<core::Uuid> layers;
  for (const auto& layer : document.animation_layers()) layers.push_back(layer.id);
  for (const auto& layer : layers) (void)document.delete_animation_layer(layer);
  document.mutable_animation_tracks().clear();
}

}  // namespace

GameCharacterSnapshot capture_game_character(const core::EditorServices& editor, const core::Uuid& root) {
  if (!editor.session.document_open()) throw std::runtime_error("Open a document before exporting a Game Character.");
  if (editor.session.transaction_active() || editor.session.text_edit())
    throw std::runtime_error("Finish or cancel the active edit before exporting a Game Character.");
  const auto& document = editor.session.document();
  if (auto problem = game_character_problem(document, root); !problem.empty()) throw std::runtime_error(problem);
  const auto* board = document.owning_artboard(root);
  GameCharacterSnapshot snapshot;
  snapshot.source = document;
  snapshot.root = root;
  // The whole artboard closure: artwork inside the character may read references,
  // Fields or graphs outside it. Only the character's own items are rendered.
  snapshot.rest = capture_replay_output(editor, board->id, RasterExportPreset{});
  remove_animation(snapshot.rest.document);
  capture_game_character_partners(editor, snapshot);  // GAME-044: Shared Atlas partners
  return snapshot;
}

}  // namespace vecto::application
