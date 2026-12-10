#include "automation_hierarchy.hpp"
#include "automation_properties.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_fields.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QJsonArray>
#include <array>
#include <cmath>

namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
constexpr int kReceiptRefusals = 48;
constexpr std::array kModes{"normal", "child", "parent", "sibling", "selection_aware"};
constexpr std::array kAnimation{"preserve_current", "keep_local", "move_to_parent", "preserve_world"};

template <std::size_t N>
std::size_t token(const QJsonObject& o, const QString& key, const std::array<const char*, N>& tokens, std::size_t fallback) {
  if (!o.contains(key) || o.value(key).isNull()) return fallback;
  const auto value = string(o, key);
  for (std::size_t i = 0; i < N; ++i) if (value == tokens[i]) return i;
  throw Error("invalid_request", "Unknown enumeration token");
}

std::vector<std::string> strings(const QJsonObject& o, const QString& key, std::size_t limit) {
  if (!o.contains(key) || o.value(key).isNull()) return {};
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

std::optional<std::string> optional_id(const QJsonObject& o, const QString& key) {
  if (!o.contains(key) || o.value(key).isNull()) return std::nullopt;
  return string(o, key).toStdString();
}

QJsonObject receipt(const HierarchyReceipt& native, EditorServices& editor) {
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) {
    result["error"] = QJsonObject{{"code", text(native.refusal->code)}, {"message", text(native.refusal->message)}};
    QJsonArray refused;
    for (const auto& item : native.refused) {
      if (refused.size() == kReceiptRefusals) break;
      refused.append(QJsonObject{{"target", text(item.target)}, {"code", text(item.code)}});
    }
    result["refused"] = refused;
    result["refused_count"] = static_cast<int>(native.refused.size());
    return result;
  }
  QJsonArray created, placements;
  for (const auto& id : native.created)
    if (created.size() < static_cast<qsizetype>(kPlacementReceipt)) created.append(text(id.text()));
  for (const auto& item : native.placements)
    placements.append(QJsonObject{{"id", text(item.id.text())}, {"artboard", text(item.artboard.text())},
        {"parent", item.parent ? QJsonValue(text(item.parent->text())) : QJsonValue()},
        {"index", static_cast<int>(item.index)}});
  result["status"] = "committed"; result["committed"] = true;
  result["mode"] = kModes[static_cast<std::size_t>(native.resolved)];
  result["created"] = created;
  result["created_count"] = static_cast<int>(native.created.size());
  result["placements"] = placements;
  result["animation_affected"] = native.animation_affected;
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}

QJsonObject create(const QJsonObject& params, EditorServices& editor, const QString& method) {
  auto request = creation_context(params, 4);
  request.kind = string(params, "kind").toStdString();
  const auto expected = state(object(params, "expected"), editor.automation.state());
  // API-010's Fields/Effectors share this flow and receipt; `attributes` are a Field layer's targets.
  std::vector<std::string> attributes{"*"};
  if (method == "field_create" && params.contains("attributes") && !params.value("attributes").isNull()) {
    if (!request.kind.starts_with("field.")) throw Error("invalid_request", "attributes apply to Fields only");
    attributes = strings(params, "attributes", kFieldAttributes);
  }
  // API-008's generator kinds share this flow and receipt (AutomationCommands::create_generator).
  const auto run = [&](const AutomationState& at) {
    return method == "field_create" ? editor.automation.create_field(at, request, attributes)
        : method == "generator_create" ? editor.automation.create_generator(at, request)
                                       : editor.automation.create(at, request);
  };
  // SDK-2a: `values` set on the created nodes in the same undo step.
  PropertyEditRequest values;
  if (creation_values(params, values)) return receipt(editor.automation.create_with_values(expected, run, std::move(values)), editor);
  return receipt(run(expected), editor);
}

QJsonObject move(const QJsonObject& params, EditorServices& editor) {
  HierarchyMoveRequest request;
  request.targets = strings(params, "targets", kHierarchyTargets);
  request.before = optional_id(params, "before");
  request.after = optional_id(params, "after");
  request.parent = optional_id(params, "parent");
  request.artboard = optional_id(params, "artboard");
  if (params.contains("index") && !params.value("index").isNull()) {
    const auto index = number(params, "index");
    if (index < 0 || index > 1e6 || std::floor(index) != index) throw Error("invalid_request", "index is a nonnegative integer");
    request.index = static_cast<std::size_t>(index);
  }
  request.animation = static_cast<HierarchyAnimationMode>(token(params, "animation", kAnimation, 0));
  return receipt(editor.automation.move(state(object(params, "expected"), editor.automation.state()), request), editor);
}
}  // namespace

QJsonObject creation_catalog() {
  QJsonArray kinds, excluded;
  for (const auto& entry : AutomationCommands::creation_catalog()) {
    QJsonArray properties;
    for (const auto property : entry.properties) properties.append(text(property));
    kinds.append(QJsonObject{{"id", text(entry.id)}, {"label", text(entry.label)}, {"family", text(entry.family)},
        {"selection_aware", entry.wraps_by_default ? "parent" : "normal"}, {"properties", properties}});
  }
  for (const auto& item : AutomationCommands::not_creatable())
    excluded.append(QJsonObject{{"id", text(item.id)}, {"reason", text(item.reason)}});
  QJsonArray modes, animation;
  for (const auto* mode : kModes) modes.append(mode);
  for (const auto* mode : kAnimation) animation.append(mode);
  return {{"kinds", kinds}, {"not_creatable", excluded}, {"modes", modes}, {"animation", animation}};
}

CreateRequest creation_context(const QJsonObject& params, int fallback) {
  CreateRequest request;
  request.mode = static_cast<CreationMode>(token(params, "mode", kModes, static_cast<std::size_t>(fallback)));
  request.references = strings(params, "references", kCreationReferences);
  request.primary = optional_id(params, "primary");
  request.animation = static_cast<HierarchyAnimationMode>(token(params, "animation", kAnimation, 0));
  return request;
}
QJsonObject hierarchy_receipt(const HierarchyReceipt& native, EditorServices& editor) { return receipt(native, editor); }

bool hierarchy_method(const QString& method) {
  return method == "create" || method == "generator_create" || method == "field_create" || method == "hierarchy_move";
}

QJsonObject hierarchy_mutation(const QString& method, const QJsonObject& params, EditorServices& editor) {
  if (method == "hierarchy_move") return move(params, editor);
  return create(params, editor, method);
}
}  // namespace vecto_desktop::automation
