#include "automation_generators.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QJsonArray>
#include <array>

namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
// Receipts stay within the 16 KiB per-record retention reservation.
constexpr int kReceiptIds = 64, kReceiptRefusals = 48;
constexpr std::array kKinds{"collapse", "release", "editable_point_cloud", "layout_fit", "add_variant",
                            "duplicate_variant", "rename_variant", "remove_variant"};
constexpr std::array kLayoutModes{"anchored", "row", "column", "grid", "wrap"};

std::vector<std::string> targets(const QJsonObject& o) {
  if (!o.value("targets").isArray()) throw Error("invalid_request", "Expected an array of IDs");
  const auto items = o.value("targets").toArray();
  if (items.size() > static_cast<qsizetype>(kGeneratorTargets)) throw Error("limit_exceeded", "Too many targets");
  std::vector<std::string> result;
  for (const auto& item : items) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 128)
      throw Error("invalid_request", "Every ID must be a bounded nonempty string");
    result.push_back(item.toString().toStdString());
  }
  return result;
}

QJsonValue name_of(const Document& document, const Uuid& id) {
  return document.contains_node(id) ? QJsonValue(text(document.name_of(id))) : QJsonValue();
}

QJsonArray ids(const std::vector<Uuid>& values) {
  QJsonArray result;
  for (const auto& id : values)
    if (result.size() < kReceiptIds) result.append(text(id.text()));
  return result;
}

QJsonValue rect(const std::optional<Rect>& value) {
  if (!value) return QJsonValue();
  return QJsonObject{{"x", value->x}, {"y", value->y}, {"width", value->width}, {"height", value->height}};
}

template <typename Native>
QJsonObject refused(QJsonObject result, const Native& native) {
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
}  // namespace

QJsonObject generator_catalog() {
  QJsonArray kinds;
  for (const auto& entry : AutomationCommands::generator_catalog())
    kinds.append(QJsonObject{{"id", text(entry.id)}, {"label", text(entry.label)}, {"family", text(entry.family)},
        {"selection_aware", entry.wraps_by_default ? "parent" : "normal"}});
  QJsonArray edits;
  for (const auto* kind : kKinds) edits.append(kind);
  return {{"kinds", kinds}, {"edits", edits}};
}

QJsonObject describe_generators(EditorServices& editor, const QJsonObject& params) {
  const auto native = editor.automation.describe_generators(targets(params));
  // Output comes from the latest published frame: never waits for a pending evaluation.
  const auto& scene = editor.frame.scene();
  const auto current = editor.automation.state();
  QJsonObject result{{"state", state(native.state)}, {"consistency", "authored_inputs_and_latest_published_output"}};
  if (native.refusal) return refused(result, native);
  const auto& document = editor.session.document();
  QJsonArray described;
  for (const auto& target : native.targets) {
    QJsonArray children, references, nested_effectors, nested_fields;
    const auto nodes = [&](const std::vector<Uuid>& ids, QJsonArray& out) {
      for (const auto& child : ids)
        out.append(QJsonObject{{"id", text(child.text())}, {"name", name_of(document, child)},
            {"enabled", document.enabled_of(child).value_or(true)}});
    };
    nodes(target.children, children);
    nodes(target.nested_effectors, nested_effectors);
    nodes(target.nested_fields, nested_fields);
    for (const auto& reference : target.references)
      references.append(QJsonObject{{"property", text(reference.property)}, {"label", text(reference.label)},
          {"source", text(reference.source.text())}, {"name", name_of(document, reference.source)}});
    const auto output = generator_output(document, scene, target.id);
    QJsonObject entry{{"id", text(target.id.text())}, {"name", name_of(document, target.id)},
        {"generator", !target.kind.empty()}, {"kind", target.kind.empty() ? QJsonValue() : QJsonValue(text(target.kind))},
        {"mode", target.mode ? QJsonValue(text(*target.mode)) : QJsonValue()}, {"enabled", target.enabled},
        {"inputs", QJsonObject{{"children", children}, {"child_count", static_cast<int>(target.child_count)},
            {"children_truncated", target.children_truncated}, {"references", references}}},
        {"nested_effectors", nested_effectors}, {"nested_fields", nested_fields},
        {"output", QJsonObject{{"items", static_cast<int>(output.items)}, {"bounds", rect(output.bounds)},
            {"points", output.points ? QJsonValue(static_cast<int>(*output.points)) : QJsonValue()},
            {"warning", output.warning ? QJsonValue(text(*output.warning)) : QJsonValue()},
            {"frame", scene.playback.frame},
            {"pending", scene.document_generation != current.revision || scene.playback.frame != current.frame}}},
        {"collapse", QJsonObject{{"available", target.collapse.empty()},
            {"reason", target.collapse.empty() ? QJsonValue() : QJsonValue(text(target.collapse))}}},
        {"releasable", target.releasable}, {"editable_point_cloud", target.editable_point_cloud},
        {"layout_item", target.layout_item}};
    if (target.layout) {
      QJsonArray variants;
      for (const auto& variant : target.layout->variants)
        variants.append(QJsonObject{{"id", text(variant.id)}, {"name", text(variant.name)}, {"enabled", variant.enabled}});
      entry["layout"] = QJsonObject{{"mode", kLayoutModes[static_cast<std::size_t>(target.layout->settings.mode)]},
                                    {"variants", variants}};
    } else {
      entry["layout"] = QJsonValue();
    }
    described.append(entry);
  }
  result["targets"] = described;
  return result;
}

bool generator_method(const QString& method) { return method == "generator_edit"; }

QJsonObject generator_mutation(const QJsonObject& params, EditorServices& editor) {
  GeneratorEditRequest request;
  const auto kind = string(params, "kind");
  std::size_t index = kKinds.size();
  for (std::size_t i = 0; i < kKinds.size(); ++i) if (kind == kKinds[i]) index = i;
  if (index == kKinds.size()) throw Error("invalid_request", "Unknown generator edit kind");
  request.kind = static_cast<GeneratorEditKind>(index);
  request.targets = targets(params);
  if (params.contains("preserve_animation") && !params.value("preserve_animation").isNull()) {
    if (!params.value("preserve_animation").isBool()) throw Error("invalid_request", "preserve_animation is a boolean");
    request.preserve_animation = params.value("preserve_animation").toBool();
  }
  if (params.contains("variant") && !params.value("variant").isNull()) request.variant = string(params, "variant").toStdString();
  if (params.contains("name") && !params.value("name").isNull()) {
    if (!params.value("name").isString() || params.value("name").toString().toUtf8().size() > 256)
      throw Error("limit_exceeded", "Variant names are at most 256 bytes");
    request.name = params.value("name").toString().toStdString();
  }
  const auto native = editor.automation.edit_generators(state(object(params, "expected"), editor.automation.state()), request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return refused(result, native);
  result["status"] = "committed"; result["committed"] = true;
  result["kind"] = kind;
  result["created"] = ids(native.created);
  result["selection"] = ids(native.selection);
  result["selection_count"] = static_cast<int>(native.selection.size());
  result["variant"] = native.variant.empty() ? QJsonValue() : QJsonValue(text(native.variant));
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}
}  // namespace vecto_desktop::automation
