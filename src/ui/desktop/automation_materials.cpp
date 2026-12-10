#include "automation_materials.hpp"
#include "automation_constraints.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_materials.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/material_object.hpp"
#include "vecto/core/session_commands.hpp"
#include <cmath>
#include <algorithm>
#include <string_view>
#include <unordered_map>
#include <QtCore/QJsonArray>
namespace vecto_desktop::automation {
QJsonObject describe_materials(vecto::core::EditorServices& editor, const QJsonObject& params) {
  const auto native = editor.automation.describe_materials(rig_ids(params, "materials", 512), rig_ids(params, "owners", 512));
  QJsonObject result{{"state", state(native.state)}, {"consistency", "authored_base_values"}, {"truncated", native.truncated}};
  if (native.refusal) {
    result["error"] = QJsonObject{{"code", text(native.refusal->code)}, {"message", text(native.refusal->message)}};
    return result;
  }
  QJsonArray materials, tags;
  for (const auto& item : native.materials) {
    // The look is the Material's graph (shader-graph.md 4.2): graph_describe reads it.
    materials.append(QJsonObject{{"id", text(item.id.text())}, {"name", text(item.name)}, {"kind", "material"},
      {"reference", text(item.reference.text())}, {"source_revision", text(item.source_revision)},
      {"source_index", static_cast<qint64>(item.source_index)},
      {"graph", item.graph ? text(item.graph->id.text()) : QString{}}});
  }
  for (const auto& tag : native.tags) {
    QJsonValue surface;
    if (tag.slot) surface = QJsonObject{{"reference", text(tag.slot->reference.text())}, {"revision", text(tag.slot->revision)},
      {"node", static_cast<qint64>(tag.slot->node)}, {"primitive", static_cast<qint64>(tag.slot->primitive)}};
    QJsonObject mapping;
    const auto& m=tag.mapping;
    mapping["uv"]=m.uv;mapping["offset_u"]=m.offset[0];mapping["offset_v"]=m.offset[1];
    mapping["scale_u"]=m.scale[0];mapping["scale_v"]=m.scale[1];mapping["rotation"]=m.rotation;
    mapping["wrap_u"]=m.wrap_u;mapping["wrap_v"]=m.wrap_v;
    tags.append(QJsonObject{{"id", text(tag.id.text())}, {"name", text(tag.name)}, {"kind", "material_tag"},
      {"owner", text(tag.owner.text())}, {"material", text(tag.material.text())},
      {"material_object", vecto::core::is_material(editor.session.document(), tag.material)}, {"surface", surface},
      {"mapping",mapping}, {"mapping_prefix",text("surface_material_tag."+tag.id.text()+".mapping.")}, {"enabled", tag.enabled}, {"enabled_property", text("surface_material_tag." + tag.id.text() + ".enabled")}});
  }
  result["materials"] = materials; result["tags"] = tags;
  return result;
}
QJsonObject material_mutation(const QJsonObject& params,vecto::core::EditorServices& editor) {
  using namespace vecto::core;
  // Resolve against live IDs before creating the native request. Refused input must
  // not append arbitrary strings to the process-wide UUID table.
  const auto& document = editor.session.document();
  std::unordered_map<std::string_view, Uuid> known;
  for (const auto& id : document.visible_order()) known.emplace(id.text(), id);
  for (const auto& board : document.artboards()) known.emplace(board.id.text(), board.id);
  for (const auto& material : document.surface_materials.all().items) known.emplace(material.id.text(), material.id);
  for (const auto& tag : document.surface_materials.all().tags) known.emplace(tag.id.text(), tag.id);
  const auto resolve = [&](const std::string& wanted) {
    const auto found = known.find(wanted);
    if (found == known.end()) throw Error("not_found", "Material request references an ID absent from this document");
    return found->second;
  };
  MaterialEditRequest request;
  request.kind=string(params,"kind",32).toStdString();
  if(params.contains("name"))request.name=string(params,"name",1024).toStdString();
  for (const auto& id : rig_ids(params, "targets", 512)) request.targets.push_back(resolve(id));
  if (params.contains("material") && !params.value("material").isNull()) {
    request.material = resolve(string(params, "material").toStdString());
  }
  if(params.contains("surface") && !params.value("surface").isNull()) {
    const auto value=object(params,"surface");SurfaceSlot slot;
    slot.reference = resolve(string(value, "reference").toStdString());
    slot.revision = string(value, "revision").toStdString();
    const auto node=number(value,"node"),primitive=number(value,"primitive");
    if(node<0 || primitive<0 || node>10000000 || primitive>10000000 || std::floor(node)!=node || std::floor(primitive)!=primitive)
      throw Error("invalid_request","Surface node and primitive must be bounded nonnegative integers");
    slot.node=std::size_t(node);slot.primitive=std::size_t(primitive);request.slot=std::move(slot);
  }
  if(request.kind=="output_size") {
    // A Material object's Output Size (procedural-materials.md MAT-013): 256 ... 8192 pixels.
    const auto size=number(params,"output_size");
    if(std::floor(size)!=size || !valid_material_output_size(static_cast<std::uint32_t>(std::clamp(size,0.0,1.0e6))))
      throw Error("invalid_request","output_size is 256, 512, 1024, 2048, 4096 or 8192");
    request.output_size=static_cast<std::uint32_t>(size);
  }
  if(request.kind=="preview_size") {
    // A Material object's Preview Size (MAT-013): 1024, 2048 or 4096 pixels; 0 is the Output Size.
    const auto size=number(params,"preview_size");
    if(std::floor(size)!=size || !valid_material_preview_size(static_cast<std::uint32_t>(std::clamp(size,0.0,1.0e6))))
      throw Error("invalid_request","preview_size is 1024, 2048 or 4096, or 0 for the Output Size");
    request.preview_size=static_cast<std::uint32_t>(size);
  }
  const auto expected=state(object(params,"expected"),editor.automation.state());
  const auto result=edit_materials(editor,expected,request);
  QJsonObject out{{"state",state(result.state)},{"dirty",editor.session.dirty()}};
  if(result.refusal) {
    out["error"]=QJsonObject{{"code",text(result.refusal->code)},{"message",text(result.refusal->message)}};return out;
  }
  QJsonArray created;
  if(request.kind=="assign") {
    for(const auto& owner:request.targets)for(const auto& tag:editor.session.document().surface_materials.all().tags)
      if(tag.owner==owner && tag.slot==request.slot)created.append(text(tag.id.text()));
  } else if(!result.created.empty())created.append(text(result.created.text()));
  out["status"]="committed";out["committed"]=true;out["created"]=created;
  out["history"]=QJsonObject{{"recorded",result.history_recorded},{"stack","document_undo"}};
  return out;
}

}
