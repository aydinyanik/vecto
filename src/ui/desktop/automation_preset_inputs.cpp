#include "automation_preset_inputs.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/automation_constraints.hpp"
#include <QtCore/QJsonArray>
namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
Uuid id(const QJsonObject& object, const char* key) {
  const auto value = string(object, key).toStdString();
  if (!is_uuid_v7(value)) throw Error("invalid_request", "Expected a UUID v7");
  return Uuid{value};
}
QJsonArray ids(const std::vector<Uuid>& values) {
  QJsonArray result; for (const auto& value : values) result.append(text(value.text())); return result;
}
}
QJsonObject describe_preset_inputs(EditorServices& editor, const QJsonObject& params) {
  const auto owner = id(params, "target");
  if (!editor.session.document().contains_node(owner)) throw Error("not_found", "The preset owner does not exist");
  QJsonArray presets;
  if (const auto* record = editor.session.document().custom_properties.of(owner)) for (const auto& preset : record->presets) {
    QJsonArray inputs;
    for (const auto& slot : preset.inputs) {
      QJsonArray kinds; for (const auto& kind : slot.accepted_kinds) kinds.append(text(kind));
      inputs.append(QJsonObject{{"id", text(slot.id.text())}, {"name", text(slot.name)}, {"objects", ids(slot.objects)},
          {"binding", slot.owned ? "owned" : "referenced"}, {"required", slot.required}, {"collection", slot.collection},
          {"accepted_kinds", kinds}, {"has_default", bool(preset.fallback_document) && !slot.defaults.empty()}});
    }
    presets.append(QJsonObject{{"id", text(preset.id.text())}, {"name", text(preset.name)},
        {"attachment_only", preset.attachment_only}, {"inputs", inputs}});
  }
  return {{"state", state(editor.automation.state())}, {"target", text(owner.text())}, {"presets", presets}};
}
QJsonObject unpack_preset(EditorServices& editor, const QJsonObject& params) {
  const auto receipt = editor.automation.unpack_preset(state(object(params, "expected"), editor.automation.state()),
      id(params, "target"), id(params, "placement"));
  if (receipt.refusal) throw Error(text(receipt.refusal->code), receipt.refusal->message.c_str());
  return {{"state", state(receipt.state)}, {"status", "committed"}, {"committed", receipt.committed},
      {"history", QJsonObject{{"recorded", receipt.history_recorded}, {"label", text(receipt.label)}, {"stack", "document_undo"}}}};
}
}
