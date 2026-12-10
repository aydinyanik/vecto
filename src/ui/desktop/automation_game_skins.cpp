// GAME-032: Skins of a defined character over the bridge (`character_edit` kind `game_skin`) and
// their description (`game_export.skins`, `game_export.active_skin`). The edits run the same native
// commands as the SKINS group in Attributes (DrawingLayerCommands), one undo step each. Active Skin
// is keyable: it is set and keyed through the generic property path (`game.active_skin` on the
// root), as the Active Skin field binds it.
#include "automation_game_skins.hpp"

#include "automation_protocol.hpp"
#include "vecto/core/character_definition.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/drawing_layer_commands.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/game_character_skins.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QJsonArray>

namespace vecto_desktop::automation {

using namespace vecto;

QJsonArray game_character_skins_json(const core::Document* document, const core::GameCharacterIntent& settings) {
  QJsonArray skins;
  for (const auto& skin : settings.skins) {
    QJsonArray entries;
    for (const auto& entry : skin.entries)
      entries.append(QJsonObject{{"layer", text(entry.layer.text())}, {"drawing", text(entry.drawing.text())}});
    QJsonObject described{{"id", text(skin.id.text())}, {"name", text(skin.name)}, {"entries", entries}};
    if (document) described["summary"] = text(core::game_character_skin_summary(*document, skin));
    skins.append(described);
  }
  return skins;
}

QJsonValue game_character_active_skin_json(const core::GameCharacterIntent& settings) {
  return settings.active_skin.empty() ? QJsonValue(QJsonValue::Null) : QJsonValue(text(settings.active_skin.text()));
}

QJsonObject game_skin_mutation(const QJsonObject& params, core::EditorServices& editor) {
  const auto current = editor.automation.state();
  QJsonObject result{{"state", state(current)}, {"dirty", editor.session.dirty()}};
  const auto refuse = [&](const char* code, const std::string& message) {
    result["error"] = QJsonObject{{"code", code}, {"message", text(message)}};
    result["refused"] = QJsonArray{};
    return result;
  };
  if (!editor.session.document_open()) return refuse("document_closed", "No document is open");
  if (state(params.value("expected").toObject(), current) != current)
    return refuse("stale_context", "The document, history, selection or editing context changed");
  const auto root_text = params.value("root").toString().toStdString();
  if (!core::is_uuid_v7(root_text)) return refuse("invalid_request", "root is the ID of a character root");
  const core::Uuid root{root_text};
  const auto& document = editor.session.document();
  if (!document.contains_node(root)) return refuse("not_found", "root does not exist");
  if (!document.characters.find(root)) return refuse("invalid_target", std::string(core::kGameExportNeedsCharacter));
  const auto action = params.value("action").toString();
  const auto skin_text = params.value("skin").toString().toStdString();
  const auto skin = core::is_uuid_v7(skin_text) ? core::Uuid{skin_text} : core::Uuid{};
  core::ActionResult native{};
  if (action == "new") {
    native = editor.drawing_layers.new_game_character_skin(root);
  } else if (action == "rename" || action == "delete") {
    if (skin.empty()) return refuse("invalid_request", "skin is the ID of one of the character's Skins");
    if (action == "rename") {
      const auto name = params.value("name").toString().trimmed().toStdString();
      native = editor.drawing_layers.rename_game_character_skin(root, skin, name);
    } else {
      native = editor.drawing_layers.delete_game_character_skin(root, skin);
    }
  } else {
    return refuse("invalid_request", "action is new, rename or delete");
  }
  result["state"] = state(editor.automation.state());
  result["dirty"] = editor.session.dirty();
  if (!native.ok) return refuse("invalid_value", native.message);
  const auto* definition = editor.session.document().characters.find(root);
  result["status"] = "committed";
  result["committed"] = true;
  result["kind"] = "game_skin";
  result["skins"] = game_character_skins_json(&editor.session.document(), definition->game_export);
  result["active_skin"] = game_character_active_skin_json(definition->game_export);
  if (action == "new") result["skin"] = text(definition->game_export.skins.back().id.text());
  return result;
}

}  // namespace vecto_desktop::automation
