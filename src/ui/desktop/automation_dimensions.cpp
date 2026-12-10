#include "automation_dimensions.hpp"
#include "automation_hierarchy.hpp"
#include "automation_properties.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_dimensions.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QJsonArray>
#include <cmath>

// API-043 (docs/slices/API-043-remaining-creation.md): Live Dimensions and Selection Objects from explicit members.
namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
constexpr int kReceiptRefusals = 48;

bool present(const QJsonObject& o, const QString& key) { return o.contains(key) && !o.value(key).isNull(); }

std::vector<std::string> ids(const QJsonObject& o, const QString& key, std::size_t limit) {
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

QJsonObject point(Point value) { return {{"x", value.x}, {"y", value.y}}; }

QJsonObject attachment(const PointAttachment& value) {
  return {{"object", text(value.object.text())},
          {"anchor", value.anchor.empty() ? QJsonValue() : QJsonValue(text(value.anchor.text()))},
          {"semantic", value.anchor.empty() ? QJsonValue(static_cast<double>(value.semantic)) : QJsonValue()}};
}

// {object, anchor | semantic | ordinal}: one attachment point as describe lists it.
DimensionEndpointRequest endpoint(const QJsonObject& params, const QString& key) {
  if (!params.value(key).isObject()) throw Error("invalid_request", (key.toStdString() + " is {object, anchor|semantic|ordinal}").c_str());
  const auto o = params.value(key).toObject();
  DimensionEndpointRequest request;
  request.object = string(o, "object").toStdString();
  if (present(o, "anchor")) request.anchor = string(o, "anchor").toStdString();
  const auto integer = [&](const char* name, double maximum) {
    const auto value = number(o, name);
    if (value < 0 || value > maximum || std::floor(value) != value)
      throw Error("invalid_request", (std::string(name) + " is a nonnegative integer").c_str());
    return value;
  };
  if (present(o, "semantic")) request.semantic = static_cast<std::uint32_t>(integer("semantic", 4294967295.0));
  if (present(o, "ordinal")) request.ordinal = static_cast<std::size_t>(integer("ordinal", 1e6));
  return request;
}

QJsonObject with_refusal(QJsonObject result, const LifecycleRefusal& refusal, const std::vector<PropertyTargetRefusal>& targets) {
  result["error"] = QJsonObject{{"code", text(refusal.code)}, {"message", text(refusal.message)}};
  QJsonArray items;
  for (const auto& item : targets) {
    if (items.size() == kReceiptRefusals) break;
    items.append(QJsonObject{{"target", text(item.target)}, {"code", text(item.code)}});
  }
  result["refused"] = items;
  result["refused_count"] = static_cast<int>(targets.size());
  return result;
}

QJsonObject create_dimension(const QJsonObject& params, EditorServices& editor, const AutomationState& expected) {
  DimensionCreateRequest request;
  request.context = creation_context(params, static_cast<int>(CreationMode::selection_aware));
  request.start = endpoint(params, "start");
  request.end = endpoint(params, "end");
  if (present(params, "offset")) request.offset = number(params, "offset");
  const auto run = [&](const AutomationState& at) { return editor.automation.create_dimension(at, request); };
  PropertyEditRequest values;  // SDK-2a: `values` in the creation's undo step.
  if (creation_values(params, values))
    return hierarchy_receipt(editor.automation.create_with_values(expected, run, std::move(values)), editor);
  return hierarchy_receipt(run(expected), editor);
}

QJsonObject attach_dimension(const QJsonObject& params, EditorServices& editor, const AutomationState& expected) {
  DimensionAttachRequest request;
  request.targets = ids(params, "targets", kDimensionTargets);
  const auto which = string(params, "endpoint", 8);
  if (which != "start" && which != "end") throw Error("invalid_request", "endpoint is start or end");
  request.start = which == "start";
  request.point = endpoint(params, "point");
  const auto native = editor.automation.attach_dimension(expected, request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return with_refusal(result, *native.refusal, native.refused);
  result["status"] = "committed"; result["committed"] = true;
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}

QJsonObject create_selection_object(const QJsonObject& params, EditorServices& editor, const AutomationState& expected) {
  CreateRequest request;
  request.references = ids(params, "members", kCreationReferences);
  if (present(params, "primary")) request.primary = string(params, "primary").toStdString();
  const auto run = [&](const AutomationState& at) { return editor.automation.create_selection_object(at, request); };
  PropertyEditRequest values;
  if (creation_values(params, values))
    return hierarchy_receipt(editor.automation.create_with_values(expected, run, std::move(values)), editor);
  return hierarchy_receipt(run(expected), editor);
}
}  // namespace

QJsonObject describe_dimensions(EditorServices& editor, const QJsonObject& params) {
  const auto targets = ids(params, "targets", kDimensionTargets);
  const auto native = editor.automation.describe_dimensions(targets);
  QJsonObject result{{"state", state(native.state)}, {"space", "world"}};
  if (native.refusal) return with_refusal(result, *native.refusal, native.refused);
  QJsonArray objects;
  for (const auto& entry : native.objects) {
    QJsonArray points;
    for (const auto& item : entry.points) {
      auto described = attachment(item.reference);
      described["ordinal"] = static_cast<double>(item.ordinal);
      described["position"] = point(item.position);
      points.append(described);
    }
    QJsonValue dimension;
    if (entry.dimension) {
      QJsonValue measurement;
      if (entry.measurement)
        measurement = QJsonObject{{"value", entry.measurement->value}, {"label", text(entry.measurement->label)},
                                  {"start", point(entry.measurement->start)}, {"end", point(entry.measurement->end)}};
      dimension = QJsonObject{{"start", attachment(entry.dimension->start)}, {"end", attachment(entry.dimension->end)},
                              {"start_label", text(entry.start_label)}, {"end_label", text(entry.end_label)},
                              {"measurement", measurement},
                              {"problem", entry.measurement ? QJsonValue() : QJsonValue(text(entry.problem))}};
    }
    objects.append(QJsonObject{{"id", text(entry.id.text())}, {"dimension", dimension}, {"points", points},
                               {"point_count", static_cast<double>(entry.point_count)},
                               {"points_truncated", entry.point_count > entry.points.size()}});
  }
  result["objects"] = objects;
  return result;
}

bool dimension_method(const QString& method) {
  return method == "dimension_create" || method == "dimension_attach" || method == "selection_object_create";
}

QJsonObject dimension_mutation(const QString& method, const QJsonObject& params, EditorServices& editor) {
  const auto expected = state(object(params, "expected"), editor.automation.state());
  if (method == "dimension_create") return create_dimension(params, editor, expected);
  if (method == "dimension_attach") return attach_dimension(params, editor, expected);
  return create_selection_object(params, editor, expected);
}
}  // namespace vecto_desktop::automation
