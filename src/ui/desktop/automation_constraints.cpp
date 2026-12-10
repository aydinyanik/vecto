#include "automation_constraints.hpp"
#include "automation_bones.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_bones.hpp"
#include "vecto/core/automation_constraints.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QJsonArray>
#include <array>

// API-026 (docs/slices/API-026-rigs-constraints.md): constraint tag describe and edits, and the shared mutation
// entry for constraint, rig and Point Selection tag edits.
namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
constexpr int kReceiptRefusals = 48;  // receipts stay within the 16 KiB retention reservation
constexpr std::array kKinds{"add", "remove", "move", "transfer", "rename", "set_target", "add_target", "remove_target",
                            "target_selection", "ik_target", "chain_end", "switch", "switch_target", "switch_space",
                            "set_offsets", "reset_offsets", "values"};

bool present(const QJsonObject& o, const QString& key) { return o.contains(key) && !o.value(key).isNull(); }
QJsonValue optional_text(const std::optional<std::string>& value) { return value ? QJsonValue(text(*value)) : QJsonValue(); }
// Plain JSON for numbers, integers, Booleans and mode tokens; colours use the protocol's typed encoding.
QJsonValue plain(const AnimationValue& v) {
  if (const auto* n = std::get_if<double>(&v)) return *n;
  if (const auto* i = std::get_if<std::int64_t>(&v)) return static_cast<qint64>(*i);
  if (const auto* b = std::get_if<bool>(&v)) return *b;
  if (const auto* s = std::get_if<std::string>(&v)) return text(*s);
  return value(v);
}

QJsonObject tag_json(const ConstraintTagView& tag) {
  QJsonArray targets;
  for (const auto& t : tag.targets)
    targets.append(QJsonObject{{"id", text(t.id)}, {"object", optional_text(t.object)}, {"weight", t.weight},
        {"offset", QJsonObject{{"x", t.offset[0]}, {"y", t.offset[1]}, {"rotation", t.offset[2]},
                               {"scale_x", t.offset[3]}, {"scale_y", t.offset[4]}}},
        {"selection", optional_text(t.selection)}});
  QJsonObject values;
  for (const auto& [member, v] : tag.values) values[text(member)] = plain(v);
  const auto& c = tag.channels;
  QJsonObject result{{"id", text(tag.id)}, {"name", text(tag.name)}, {"kind", text(tag.kind)},
      {"index", static_cast<int>(tag.index)}, {"enabled", tag.enabled}, {"strength", tag.strength},
      {"space", text(tag.space)},
      {"channels", QJsonObject{{"position_x", c[0]}, {"position_y", c[1]}, {"rotation", c[2]}, {"scale_x", c[3]},
                               {"scale_y", c[4]}}},
      {"targets", targets}, {"values", values},
      {"ik", tag.chain ? QJsonValue(QJsonObject{{"end_bone", optional_text(tag.end_bone)},
                                                {"end_target", optional_text(tag.end_target)},
                                                {"bend_target", optional_text(tag.bend_target)}})
                       : QJsonValue()},
      {"diagnostic", tag.published ? QJsonValue(QJsonObject{{"applied", tag.applied}, {"problem", text(tag.problem)},
                                                            {"note", text(tag.note)}})
                                   : QJsonValue()}};
  return result;
}

ConstraintEditRequest constraint_request(const QJsonObject& params) {
  const auto token = string(params, "kind");
  const auto found = std::ranges::find_if(kKinds, [&](const char* k) { return token == k; });
  if (found == kKinds.end()) throw Error("invalid_request", "Unknown constraint edit kind");
  ConstraintEditRequest request;
  request.kind = static_cast<ConstraintEditKind>(found - kKinds.begin());
  using Kind = ConstraintEditKind;
  const auto tag = [&] { request.tag = string(params, "tag").toStdString(); };
  const auto entry = [&] { request.entry = string(params, "entry").toStdString(); };
  const auto nullable = [&](const char* key) {
    if (!params.contains(key)) throw Error("invalid_request", "Name the object, or null to clear it");
    request.object = rig_optional_id(params, key);
  };
  switch (request.kind) {
    case Kind::add:
      request.ids = rig_ids(params, "owners", kConstraintTargets);
      request.objects = rig_ids(params, "targets", kConstraintAddTargets);
      request.constraint_kind = string(params, "constraint").toStdString();
      break;
    case Kind::remove: case Kind::set_offsets: case Kind::reset_offsets:
      request.ids = rig_ids(params, "tags", kConstraintTargets);
      break;
    case Kind::switch_tags:
      request.ids = rig_ids(params, "tags", kConstraintTargets);
      if (!params.value("on").isBool()) throw Error("invalid_request", "on must be a Boolean");
      request.flag = params.value("on").toBool();
      break;
    case Kind::move: {
      tag();
      const auto index = number(params, "index");
      if (index < 0 || index > 4096 || index != static_cast<double>(static_cast<int>(index)))
        throw Error("invalid_request", "index must be a whole number 0 to 4096");
      request.index = static_cast<std::size_t>(index);
      break;
    }
    case Kind::transfer:
      tag();
      request.object = rig_optional_id(params, "destination");
      request.flag = params.value("copy").toBool(false);
      break;
    case Kind::rename: tag(); request.name = string(params, "name", 256).toStdString(); break;
    case Kind::set_target: tag(); entry(); nullable("object"); break;
    case Kind::add_target: tag(); request.object = rig_optional_id(params, "object"); break;
    case Kind::remove_target: case Kind::switch_target: tag(); entry(); break;
    case Kind::target_selection: tag(); entry(); nullable("selection"); break;
    case Kind::ik_target: {
      tag();
      const auto role = string(params, "role");
      if (role != "end" && role != "bend") throw Error("invalid_request", "role is end or bend");
      request.flag = role == "bend";
      nullable("object");
      break;
    }
    case Kind::chain_end: tag(); nullable("bone"); break;
    case Kind::switch_space:
      tag();
      if (present(params, "entry")) entry();
      break;
    case Kind::values: {
      if (!params.value("edits").isArray()) throw Error("invalid_request", "edits must be an array");
      const auto edits = params.value("edits").toArray();
      if (edits.size() > static_cast<qsizetype>(kConstraintValueEdits)) throw Error("limit_exceeded", "Too many value edits");
      for (const auto& item : edits) {
        if (!item.isObject()) throw Error("invalid_request", "Each edit is an object");
        const auto edit = item.toObject();
        ConstraintValueEdit value;
        value.tag = string(edit, "tag").toStdString();
        value.member = string(edit, "member").toStdString();
        const auto v = edit.value("value");
        if (v.isBool()) value.value = v.toBool();
        else if (v.isDouble()) value.value = v.toDouble();
        else if (v.isString() && v.toString().toUtf8().size() <= 128) value.value = v.toString().toStdString();
        else throw Error("invalid_request", "A value is a number, Boolean or short string");
        request.values.push_back(std::move(value));
      }
      break;
    }
  }
  return request;
}

QJsonObject with_refusal(QJsonObject result, const LifecycleRefusal& refusal, const std::vector<PropertyTargetRefusal>& targets) {
  result["error"] = QJsonObject{{"code", text(refusal.code)}, {"message", text(refusal.message)}};
  QJsonArray items;
  for (const auto& item : targets) {
    if (items.size() == kReceiptRefusals) break;
    QJsonObject entry{{"target", text(item.target)}, {"code", text(item.code)}};
    if (!item.property.empty()) entry["member"] = text(item.property);
    items.append(entry);
  }
  result["refused"] = items;
  result["refused_count"] = static_cast<int>(targets.size());
  return result;
}
}  // namespace

std::vector<std::string> rig_ids(const QJsonObject& o, const QString& key, std::size_t limit) {
  if (!present(o, key)) return {};
  if (!o.value(key).isArray()) throw Error("invalid_request", "Expected an array of IDs");
  const auto items = o.value(key).toArray();
  if (items.size() > static_cast<qsizetype>(limit)) throw Error("limit_exceeded", "Too many IDs");
  std::vector<std::string> result;
  for (const auto& item : items) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 128)
      throw Error("invalid_request", "Every ID must be a bounded nonempty string");
    result.push_back(item.toString().toStdString());
  }
  return result;
}

std::optional<std::string> rig_optional_id(const QJsonObject& o, const QString& key) {
  if (!present(o, key)) return std::nullopt;
  return string(o, key).toStdString();
}

QJsonObject describe_constraints(EditorServices& editor, const QJsonObject& params) {
  const auto owners = rig_ids(params, "owners", kConstraintTargets);
  const auto native = editor.automation.describe_constraints(owners);
  QJsonObject result{{"state", state(native.state)}, {"consistency", "authored_base_values"},
                     {"diagnostics", "last_published"}};
  if (native.refusal) return with_refusal(result, *native.refusal, native.refused);
  QJsonArray items;
  for (const auto& owner : native.owners) {
    QJsonArray tags;
    for (const auto& tag : owner.tags) tags.append(tag_json(tag));
    items.append(QJsonObject{{"owner", text(owner.owner)}, {"tags", tags}});
  }
  result["owners"] = items;
  result["truncated"] = native.truncated;
  return result;
}

bool rig_method(const QString& method) {
  return method == "constraint_edit" || method == "rig_edit" || method == "point_tag_edit" || method == "bone_edit" ||
         method == "pose_edit";
}

QJsonObject rig_mutation(const QString& method, const QJsonObject& params, EditorServices& editor) {
  const auto expected = state(object(params, "expected"), editor.automation.state());
  RigEditReceipt native;
  if (method == "constraint_edit") native = editor.automation.edit_constraints(expected, constraint_request(params));
  else if (method == "rig_edit") native = editor.automation.edit_rigs(expected, rig_request(params));
  else if (method == "bone_edit") native = editor.automation.edit_bones(expected, bone_request(params, editor));
  else if (method == "pose_edit") native = editor.automation.edit_poses(expected, pose_request(params, editor));
  else native = editor.automation.edit_point_tags(expected, point_tag_request(params));
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return with_refusal(result, *native.refusal, native.refused);
  QJsonArray created;
  for (const auto& id : native.created) created.append(text(id));
  result["status"] = "committed";
  result["committed"] = true;
  result["kind"] = params.value("kind").toString();
  result["created"] = created;
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}
}  // namespace vecto_desktop::automation
