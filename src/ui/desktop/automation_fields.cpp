#include "automation_fields.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_fields.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "../windows/effector_field_creation_catalog.hpp"
#include <QtCore/QJsonArray>
#include <array>
#include <cmath>

namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
// Receipts stay within the 16 KiB per-record retention reservation.
constexpr int kReceiptIds = 64, kReceiptRefusals = 48;
constexpr int kFieldObjectList = 256;
constexpr std::array kKinds{"layers", "assign", "effectors", "profile", "objects"};
constexpr std::array kLayerKinds{"source", "group", "remap", "rescale", "math", "clamp", "invert", "echo"};
constexpr std::array kLayerModes{"mask", "value"};
constexpr std::array kValueTypes{"scalar", "vector2", "color", "text"};
constexpr std::array kCloneSpaces{"document", "nearest_clone", "final_clone"};
constexpr std::array kPointSampling{"automatic", "whole_object", "per_point", "per_object"};
constexpr std::array kPointDetail{"smooth", "fast"};
constexpr std::array kGrowthOutputs{"field", "reveal", "age", "front", "arrival", "speed_map", "direction"};
constexpr std::array kEchoResponses{"trail", "spring", "trail_spring"};

template <typename Enum, std::size_t N>
std::optional<Enum> token(const QJsonObject& o, const QString& key, const std::array<const char*, N>& tokens) {
  if (!o.contains(key) || o.value(key).isNull()) return std::nullopt;
  const auto value = string(o, key);
  for (std::size_t i = 0; i < N; ++i) if (value == tokens[i]) return static_cast<Enum>(i);
  throw Error("invalid_request", "Unknown enumeration token");
}
template <typename Enum, std::size_t N>
QString name(Enum value, const std::array<const char*, N>& tokens) {
  const auto index = static_cast<std::size_t>(value);
  return index < N ? QString::fromLatin1(tokens[index]) : QString();
}

std::vector<std::string> strings(const QJsonObject& o, const QString& key, std::size_t limit) {
  if (!o.value(key).isArray()) throw Error("invalid_request", "Expected an array of strings");
  const auto items = o.value(key).toArray();
  if (items.size() > static_cast<qsizetype>(limit)) throw Error("limit_exceeded", "Too many entries");
  std::vector<std::string> result;
  for (const auto& item : items) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 128)
      throw Error("invalid_request", "Every entry must be a bounded nonempty string");
    result.push_back(item.toString().toStdString());
  }
  return result;
}
QJsonArray objects(const QJsonObject& o, const QString& key, std::size_t limit) {
  if (!o.value(key).isArray()) throw Error("invalid_request", "Expected an array of objects");
  const auto items = o.value(key).toArray();
  if (items.size() > static_cast<qsizetype>(limit)) throw Error("limit_exceeded", "Too many entries");
  for (const auto& item : items) if (!item.isObject()) throw Error("invalid_request", "Expected an array of objects");
  return items;
}
bool present(const QJsonObject& o, const QString& key) { return o.contains(key) && !o.value(key).isNull(); }
std::optional<double> optional_number(const QJsonObject& o, const QString& key) {
  return present(o, key) ? std::optional{number(o, key)} : std::nullopt;
}
std::optional<bool> optional_bool(const QJsonObject& o, const QString& key) {
  if (!present(o, key)) return std::nullopt;
  if (!o.value(key).isBool()) throw Error("invalid_request", "Expected a boolean");
  return o.value(key).toBool();
}
std::string optional_string(const QJsonObject& o, const QString& key) {
  return present(o, key) ? string(o, key).toStdString() : std::string{};
}
std::optional<Point> optional_point(const QJsonObject& o, const QString& key) {
  if (!present(o, key)) return std::nullopt;
  if (!o.value(key).isObject()) throw Error("invalid_request", "Points are {x, y} objects");
  const auto value = o.value(key).toObject();
  return Point{number(value, "x"), number(value, "y")};
}
std::vector<DeformerRemapPoint> curve(const QJsonObject& o, const QString& key) {
  std::vector<DeformerRemapPoint> result;
  for (const auto& item : objects(o, key, kFieldProfilePoints)) {
    const auto value = item.toObject();
    result.push_back({optional_string(value, "id"), optional_number(value, "position"), optional_number(value, "value"),
        optional_point(value, "in_handle"), optional_point(value, "out_handle"), optional_bool(value, "linked")});
  }
  return result;
}

QJsonValue name_of(const Document& document, const Uuid& id) {
  return document.contains_node(id) ? QJsonValue(text(document.name_of(id))) : QJsonValue();
}
QJsonObject point(Point value) { return {{"x", value.x}, {"y", value.y}}; }
QJsonValue id_or_null(const std::optional<Uuid>& id) { return id ? QJsonValue(text(id->text())) : QJsonValue(); }
QJsonValue rect(const std::optional<Rect>& value) {
  if (!value) return QJsonValue();
  return QJsonObject{{"x", value->x}, {"y", value->y}, {"width", value->width}, {"height", value->height}};
}
QJsonArray points(const std::vector<SplineProfilePoint>& values) {
  QJsonArray result;
  for (const auto& value : values)
    result.append(QJsonObject{{"id", text(value.id.text())}, {"position", value.position}, {"value", value.value},
        {"in_handle", point(value.in_handle)}, {"out_handle", point(value.out_handle)}, {"linked", value.tangents_linked}});
  return result;
}

QJsonObject layer_json(const Document& document, const FieldAssignment& layer) {
  QJsonArray attributes;
  for (const auto& target : layer.target_properties) attributes.append(text(target));
  const bool source = layer.kind == FieldLayerKind::source;
  return {{"id", text(layer.id.text())}, {"kind", name(layer.kind, kLayerKinds)},
      {"field", source ? QJsonValue(text(layer.field_id.text())) : QJsonValue()},
      {"field_name", source ? name_of(document, layer.field_id) : QJsonValue()}, {"parent", id_or_null(layer.parent_id)},
      {"enabled", layer.enabled}, {"name", text(layer.name)}, {"mode", name(layer.mode, kLayerModes)},
      {"blend", text(field_blend_mode_name(layer.blend_mode))}, {"strength", layer.strength}, {"attributes", attributes},
      {"low", layer.low}, {"high", layer.high}, {"input_low", layer.input_low}, {"input_high", layer.input_high},
      {"value_type", name(layer.value_type, kValueTypes)},
      {"vector_low", QJsonObject{{"x", layer.vector_low.x}, {"y", layer.vector_low.y}}},
      {"vector_high", QJsonObject{{"x", layer.vector_high.x}, {"y", layer.vector_high.y}}},
      {"clone_space", name(layer.clone_space, kCloneSpaces)}, {"point_sampling", name(layer.point_sampling, kPointSampling)},
      {"point_detail", name(layer.point_detail, kPointDetail)},
      {"growth_output", name(layer.growth_output, kGrowthOutputs)},
      {"remap", layer.kind == FieldLayerKind::remap ? QJsonValue(points(layer.remap)) : QJsonValue()},
      {"echo", layer.kind != FieldLayerKind::echo ? QJsonValue() : QJsonValue(QJsonObject{
          {"response", name(layer.echo_response, kEchoResponses)}, {"frames", static_cast<qint64>(layer.echo_frames)},
          {"fade", layer.echo_fade}, {"spring", layer.echo_spring}, {"damping", layer.echo_damping}})}};
}

QJsonObject describe_one(const Document& document, const EvaluatedScene& scene, const AutomationState& current,
                         const FieldDescription& target) {
  QJsonObject entry{{"id", text(target.id.text())}, {"name", name_of(document, target.id)},
      {"role", target.role.empty() ? QJsonValue() : QJsonValue(text(target.role))},
      {"kind", target.kind.empty() ? QJsonValue() : QJsonValue(text(target.kind))}, {"enabled", target.enabled}};
  QJsonArray profiles, used_by;
  for (const auto& profile : target.profiles)
    profiles.append(QJsonObject{{"name", text(profile.name)}, {"points", points(profile.points)}});
  for (const auto& id : target.used_by) used_by.append(QJsonObject{{"id", text(id.text())}, {"name", name_of(document, id)}});
  entry["profiles"] = profiles;
  entry["used_by"] = used_by;
  entry["used_by_count"] = static_cast<int>(target.used_by_count);
  entry["used_by_truncated"] = target.used_by_count > target.used_by.size();
  entry["layers"] = QJsonValue();
  entry["layer_count"] = QJsonValue();
  if (target.layers) {
    QJsonArray layers;
    for (const auto& layer : *target.layers) layers.append(layer_json(document, layer));
    entry["layers"] = layers;
    entry["layer_count"] = static_cast<int>(target.layer_count);
    entry["layers_truncated"] = target.layer_count > target.layers->size();
  }
  entry["effectors"] = QJsonValue();
  if (target.effectors) {
    QJsonArray effectors;
    for (const auto& item : *target.effectors) {
      const auto* effector = document.find_effector(item.effector_id);
      effectors.append(QJsonObject{{"effector", text(item.effector_id.text())}, {"name", name_of(document, item.effector_id)},
          {"kind", effector ? QJsonValue(text("effector." + std::string(effector_kind_name(effector->kind)))) : QJsonValue()},
          {"enabled", document.enabled_of(item.effector_id).value_or(true)}, {"strength", item.strength},
          {"member_anchor", text(generated_member_anchor_name(item.member_anchor))},
          {"text_grouping", text(text_effector_grouping_name(item.text_grouping))},
          {"selection", id_or_null(item.selection_id)}, {"weight_map", id_or_null(item.weight_map_id)}});
    }
    entry["effectors"] = effectors;
  }
  entry["output"] = QJsonValue();
  if (target.role.empty() && (target.layers || target.effectors)) {
    const auto output = generator_output(document, scene, target.id);
    entry["output"] = QJsonObject{{"items", static_cast<int>(output.items)}, {"bounds", rect(output.bounds)},
        {"frame", scene.playback.frame},
        {"pending", scene.document_generation != current.revision || scene.playback.frame != current.frame}};
  }
  return entry;
}

FieldLayerSpec layer_spec(const QJsonObject& o) {
  FieldLayerSpec spec;
  spec.id = optional_string(o, "id");
  spec.key = optional_string(o, "key");
  spec.kind = token<FieldLayerKind>(o, "kind", kLayerKinds);
  spec.field = optional_string(o, "field");
  if (o.contains("parent")) { spec.parent_set = true; spec.parent = optional_string(o, "parent"); }
  spec.enabled = optional_bool(o, "enabled");
  if (present(o, "name")) spec.name = string(o, "name", 256).toStdString();
  spec.mode = token<FieldLayerMode>(o, "mode", kLayerModes);
  if (present(o, "blend")) {
    spec.blend = parse_field_blend_mode(string(o, "blend").toStdString());
    if (!spec.blend) throw Error("invalid_request", "Unknown blend mode");
  }
  spec.strength = optional_number(o, "strength");
  spec.low = optional_number(o, "low");
  spec.value_type = token<FieldValueType>(o, "value_type", kValueTypes);
  const auto point = [&](const QString& key) -> std::optional<Point> {
    if (!present(o, key)) return std::nullopt;
    if (!o.value(key).isObject()) throw Error("invalid_request", "A vector range is {x, y}");
    const auto value = o.value(key).toObject();
    return Point{number(value, "x"), number(value, "y")};
  };
  spec.vector_low = point("vector_low");
  spec.vector_high = point("vector_high");
  spec.high = optional_number(o, "high");
  spec.input_low = optional_number(o, "input_low");
  spec.input_high = optional_number(o, "input_high");
  if (present(o, "attributes")) spec.attributes = strings(o, "attributes", kFieldAttributes);
  spec.clone_space = token<FieldCloneSpace>(o, "clone_space", kCloneSpaces);
  spec.point_sampling = token<FieldPointSampling>(o, "point_sampling", kPointSampling);
  spec.point_detail = token<FieldPointDetail>(o, "point_detail", kPointDetail);
  spec.growth_output = token<FieldGrowthOutput>(o, "growth_output", kGrowthOutputs);
  spec.echo_response = token<FieldEchoResponse>(o, "echo_response", kEchoResponses);
  spec.echo_frames = optional_number(o, "echo_frames");
  spec.echo_fade = optional_number(o, "echo_fade");
  spec.echo_spring = optional_number(o, "echo_spring");
  spec.echo_damping = optional_number(o, "echo_damping");
  if (present(o, "remap")) spec.remap = curve(o, "remap");
  return spec;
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
QJsonArray ids(const std::vector<Uuid>& values) {
  QJsonArray result;
  for (const auto& id : values)
    if (result.size() < kReceiptIds) result.append(text(id.text()));
  return result;
}
}  // namespace

QJsonObject field_layer_json(const Document& document, const FieldAssignment& layer) {
  return layer_json(document, layer);
}

QJsonObject describe_fields(EditorServices& editor, const QJsonObject& params) {
  const auto native = editor.automation.describe_fields(strings(params, "targets", kFieldTargets));
  // Output comes from the latest published frame: never waits for a pending evaluation.
  const auto& scene = editor.frame.scene();
  const auto current = editor.automation.state();
  QJsonObject result{{"state", state(native.state)}, {"consistency", "authored_intent_and_latest_published_output"}};
  if (native.refusal) return refused(result, native);
  QJsonArray described;
  for (const auto& target : native.targets) described.append(describe_one(editor.session.document(), scene, current, target));
  result["targets"] = described;
  return result;
}

bool field_method(const QString& method) { return method == "field_edit"; }

QJsonObject field_mutation(const QJsonObject& params, EditorServices& editor) {
  FieldEditRequest request;
  const auto kind = string(params, "kind");
  std::size_t index = kKinds.size();
  for (std::size_t i = 0; i < kKinds.size(); ++i) if (kind == kKinds[i]) index = i;
  if (index == kKinds.size()) throw Error("invalid_request", "Unknown field edit kind");
  request.kind = static_cast<FieldEditKind>(index);
  switch (request.kind) {
    case FieldEditKind::layers:
      for (const auto& item : objects(params, "lists", kFieldTargets)) {
        const auto list = item.toObject();
        FieldLayerList entry{string(list, "owner").toStdString(), {}};
        for (const auto& layer : objects(list, "layers", kFieldLayers)) entry.layers.push_back(layer_spec(layer.toObject()));
        request.lists.push_back(std::move(entry));
      }
      break;
    case FieldEditKind::assign:
      request.source = string(params, "source").toStdString();
      for (const auto& item : objects(params, "destinations", kFieldTargets)) {
        const auto destination = item.toObject();
        FieldAssignDestination entry{string(destination, "owner").toStdString(), optional_string(destination, "parent"), {}};
        if (const auto gap = optional_number(destination, "index")) {
          if (*gap < 0 || *gap > 1e6 || std::floor(*gap) != *gap) throw Error("invalid_request", "index is a nonnegative integer");
          entry.index = static_cast<std::size_t>(*gap);
        }
        request.destinations.push_back(std::move(entry));
      }
      if (present(params, "attributes")) request.attributes = strings(params, "attributes", kFieldAttributes);
      break;
    case FieldEditKind::objects:
      request.owner = string(params, "field").toStdString();
      request.list = string(params, "list").toStdString();
      request.objects = strings(params, "objects", kFieldObjectList);
      break;
    case FieldEditKind::effectors:
      request.owner = string(params, "owner").toStdString();
      for (const auto& item : objects(params, "effectors", kFieldEffectors)) {
        const auto value = item.toObject();
        FieldEffectorSpec spec{string(value, "effector").toStdString(), optional_number(value, "strength"), {}, {}};
        if (present(value, "member_anchor")) {
          spec.member_anchor = parse_generated_member_anchor(string(value, "member_anchor").toStdString());
          if (!spec.member_anchor) throw Error("invalid_request", "Unknown member_anchor");
        }
        if (present(value, "text_grouping")) {
          spec.text_grouping = parse_text_effector_grouping(string(value, "text_grouping").toStdString());
          if (!spec.text_grouping) throw Error("invalid_request", "Unknown text_grouping");
        }
        request.effectors.push_back(std::move(spec));
      }
      break;
    case FieldEditKind::profile:
      request.targets = strings(params, "targets", kFieldTargets);
      request.profile = string(params, "profile").toStdString();
      request.points = curve(params, "points");
      request.replace_values = optional_bool(params, "replace_values").value_or(false);
      break;
  }
  const auto native = editor.automation.edit_fields(state(object(params, "expected"), editor.automation.state()), request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return refused(result, native);
  result["status"] = "committed"; result["committed"] = true;
  result["kind"] = kind;
  QJsonArray added;
  for (const auto& [owner, layer] : native.added)
    if (added.size() < kReceiptIds) added.append(QJsonObject{{"owner", text(owner.text())}, {"layer", text(layer.text())}});
  result["added"] = added;
  result["added_count"] = static_cast<int>(native.added.size());
  result["created"] = ids(native.created);
  result["selection"] = ids(native.selection);
  result["selection_count"] = static_cast<int>(native.selection.size());
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}
}  // namespace vecto_desktop::automation
