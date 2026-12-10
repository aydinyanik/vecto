#include "automation_references.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QJsonArray>
#include <array>

namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
// Receipts stay within the 16 KiB per-record retention reservation.
constexpr int kReceiptIds = 64, kReceiptRefusals = 48;
constexpr std::array kKinds{"set", "make_master", "localize", "unlocalize", "reset_overrides", "clear_inactive"};

std::vector<std::string> strings(const QJsonObject& o, const QString& key, std::size_t limit, bool required) {
  if (!o.contains(key) || o.value(key).isNull()) {
    if (required) throw Error("invalid_request", "Expected an array of IDs");
    return {};
  }
  if (!o.value(key).isArray()) throw Error("invalid_request", "Expected an array of strings");
  const auto items = o.value(key).toArray();
  if (items.size() > static_cast<qsizetype>(limit)) throw Error("limit_exceeded", "Too many entries");
  std::vector<std::string> result;
  for (const auto& item : items) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 256)
      throw Error("invalid_request", "Every entry must be a bounded nonempty string");
    result.push_back(item.toString().toStdString());
  }
  return result;
}

QJsonValue id_value(const std::optional<Uuid>& id) { return id ? QJsonValue(text(id->text())) : QJsonValue(); }

QJsonValue name_value(const Document& document, const std::optional<Uuid>& id) {
  if (!id || !document.contains_node(*id)) return QJsonValue();
  return text(document.name_of(*id));
}

template <typename Native>
QJsonObject refused(QJsonObject result, const Native& native) {
  result["error"] = QJsonObject{{"code", text(native.refusal->code)}, {"message", text(native.refusal->message)}};
  QJsonArray refused;
  for (const auto& item : native.refused) {
    if (refused.size() == kReceiptRefusals) break;
    QJsonObject entry{{"code", text(item.code)}};
    entry["target"] = item.target.empty() ? QJsonValue() : QJsonValue(text(item.target));
    entry["property"] = item.property.empty() ? QJsonValue() : QJsonValue(text(item.property));
    refused.append(entry);
  }
  result["refused"] = refused;
  result["refused_count"] = static_cast<int>(native.refused.size());
  return result;
}
}  // namespace

QJsonObject describe_references(EditorServices& editor, const QJsonObject& params) {
  const auto targets = strings(params, "targets", kReferenceTargets, true);
  const auto native = editor.automation.describe_references(targets);
  QJsonObject result{{"state", state(native.state)}, {"consistency", "authored_base_and_latest_evaluated"}};
  if (native.refusal) return refused(result, native);
  const auto& document = editor.session.document();
  QJsonArray described;
  for (const auto& target : native.targets) {
    QJsonArray references;
    for (const auto& r : target.references)
      references.append(QJsonObject{{"property", text(r.property)}, {"label", text(r.label)}, {"accepts", text(r.accepts)},
          {"required", r.required}, {"animatable", r.animatable}, {"sampling", "step"}, {"keyed", r.keyed},
          {"track_enabled", r.track_enabled}, {"value", id_value(r.base)}, {"sampled", id_value(r.sampled)},
          {"name", name_value(document, r.base)}});
    QJsonObject entry{{"id", text(target.owner.text())}, {"references", references}};
    if (target.instance) {
      const auto& i = *target.instance;
      QJsonArray overrides, overridable;
      for (const auto& o : i.overrides)
        overrides.append(QJsonObject{{"property", text(o.property)}, {"target", id_value(o.target)}, {"active", o.active}});
      for (const auto& property : i.overridable) overridable.append(text(property));
      entry["instance"] = QJsonObject{{"source", text(i.source.text())}, {"source_name", name_value(document, i.source)},
          {"keyed_source", i.keyed_source}, {"override_count", static_cast<int>(i.override_count)},
          {"inactive_count", static_cast<int>(i.inactive_count)}, {"overrides", overrides},
          {"overrides_truncated", i.overrides_truncated}, {"overridable", overridable},
          {"overridable_truncated", i.overridable_truncated},
          {"make_master", QJsonObject{{"available", i.make_master.empty()},
              {"reason", i.make_master.empty() ? QJsonValue() : QJsonValue(text(i.make_master))}}}};
    } else {
      entry["instance"] = QJsonValue();
    }
    described.append(entry);
  }
  result["targets"] = described;
  return result;
}

bool reference_method(const QString& method) { return method == "reference_edit"; }

QJsonObject reference_mutation(const QJsonObject& params, EditorServices& editor) {
  ReferenceEditRequest request;
  const auto kind = string(params, "kind");
  std::size_t index = kKinds.size();
  for (std::size_t i = 0; i < kKinds.size(); ++i) if (kind == kKinds[i]) index = i;
  if (index == kKinds.size()) throw Error("invalid_request", "Unknown reference edit kind");
  request.kind = static_cast<ReferenceEditKind>(index);
  request.targets = strings(params, "targets", kReferenceTargets, true);
  if (request.kind == ReferenceEditKind::set) {
    request.property = string(params, "property", 256).toStdString();
    if (params.contains("source") && !params.value("source").isNull()) request.source = string(params, "source").toStdString();
  }
  request.properties = strings(params, "properties", kReferenceProperties, false);
  if (params.contains("frame") && !params.value("frame").isNull()) request.frame = number(params, "frame");
  const auto native = editor.automation.edit_references(state(object(params, "expected"), editor.automation.state()), request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return refused(result, native);
  QJsonArray changed;
  for (const auto& id : native.changed)
    if (changed.size() < kReceiptIds) changed.append(text(id.text()));
  result["status"] = "committed"; result["committed"] = true;
  result["kind"] = kind;
  result["changed"] = changed;
  result["changed_count"] = static_cast<int>(native.changed.size());
  result["master"] = id_value(native.master);
  result["frame"] = request.frame ? QJsonValue(*request.frame) : QJsonValue();
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}
}  // namespace vecto_desktop::automation
