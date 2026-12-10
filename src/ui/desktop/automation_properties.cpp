#include "automation_properties.hpp"
#include "automation_custom_interface.hpp"
#include "automation_preset_inputs.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/barcode_options.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/property_definitions.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QJsonArray>
#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>
#include <vector>

namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
// Receipts stay within the 16 KiB per-record retention reservation.
constexpr int kReceiptResults = 64, kReceiptRefusals = 48;
constexpr int kStringBytes = 1024;

std::vector<std::string> names(const QJsonObject& o, const QString& key, std::size_t maximum, bool required) {
  std::vector<std::string> result;
  if (!o.contains(key) && !required) return result;
  if (!o.value(key).isArray()) throw Error("invalid_request", "Expected an array of bounded strings");
  const auto input = o.value(key).toArray();
  if (input.size() > static_cast<qsizetype>(maximum)) throw Error("limit_exceeded", "The list exceeds the advertised limit");
  for (const auto& item : input) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 128)
      throw Error("invalid_request", "Every entry must be a bounded nonempty string");
    result.push_back(item.toString().toStdString());
  }
  return result;
}

QString type_name(PropertyType type) {
  static constexpr std::array<const char*, 6> names{"number", "boolean", "color", "visibility", "string", "alignment"};
  return names[static_cast<std::size_t>(type)];
}

QJsonValue encoded(const std::optional<AnimationValue>& v) {
  if (!v) return QJsonValue();
  if (const auto* i = std::get_if<std::int64_t>(&*v)) return QJsonObject{{"type", "number"}, {"value", static_cast<double>(*i)}, {"integer", true}};
  if (const auto* b = std::get_if<bool>(&*v)) return QJsonObject{{"type", "boolean"}, {"value", *b}};
  if (const auto* s = std::get_if<std::string>(&*v)) {
    auto shown = text(*s);
    const bool truncated = shown.toUtf8().size() > 256;
    while (shown.toUtf8().size() > 256) shown.chop(1);
    return QJsonObject{{"type", "string"}, {"value", shown}, {"truncated", truncated}};
  }
  return value(*v);
}

PropertyValue decoded(const QJsonObject& o) {
  const auto type = string(o, "type");
  if (type == "number") return number(o, "value");
  if (type == "boolean") {
    if (!o.value("value").isBool()) throw Error("invalid_request", "Boolean values need value: true/false");
    return o.value("value").toBool();
  }
  if (type == "string") {
    if (!o.value("value").isString() || o.value("value").toString().toUtf8().size() > kStringBytes)
      throw Error("invalid_request", "String values are limited to 1024 bytes");
    return o.value("value").toString().toStdString();
  }
  if (type != "color" || string(o, "encoding") != "srgb")
    throw Error("unsupported_value", "Use number, boolean, string or an explicitly tagged straight sRGB color");
  const auto rgba = o.value("rgba").toArray();
  if (rgba.size() != 4) throw Error("invalid_request", "Color requires four floating components");
  for (const auto& c : rgba)
    if (!c.isDouble() || !std::isfinite(c.toDouble())) throw Error("invalid_request", "Color components must be finite");
  return Color{rgba[0].toDouble(), rgba[1].toDouble(), rgba[2].toDouble(), rgba[3].toDouble()};
}

QJsonArray refusals(const std::vector<PropertyTargetRefusal>& refused) {
  QJsonArray result;
  for (const auto& item : refused) {
    if (result.size() == kReceiptRefusals) break;
    QJsonObject entry{{"code", text(item.code)}};
    entry["target"] = item.target.empty() ? QJsonValue() : QJsonValue(text(item.target));
    entry["property"] = item.property.empty() ? QJsonValue() : QJsonValue(text(item.property));
    result.append(entry);
  }
  return result;
}

template <typename Receipt>
QJsonObject refused(QJsonObject result, const Receipt& native) {
  result["error"] = QJsonObject{{"code", text(native.refusal->code)}, {"message", text(native.refusal->message)}};
  result["refused"] = refusals(native.refused);
  result["refused_count"] = static_cast<int>(native.refused.size());
  return result;
}

template <typename T, std::size_t N>
T token(const QJsonObject& o, const QString& key, const std::array<const char*, N>& tokens) {
  const auto value = string(o, key);
  for (std::size_t i = 0; i < N; ++i) if (value == tokens[i]) return static_cast<T>(i);
  throw Error("invalid_request", "Unknown enumeration token");
}

std::vector<AutomationPropertyEdit> decode_edits(const QJsonObject& params, const QString& key) {
  if (!params.value(key).isArray()) throw Error("invalid_request", "Property edits must be an array");
  const auto edits = params.value(key).toArray();
  if (edits.isEmpty() || edits.size() > static_cast<qsizetype>(kPropertyEdits)) throw Error("limit_exceeded", "Use 1 to 16 property edits");
  std::vector<AutomationPropertyEdit> result;
  for (const auto& item : edits) {
    if (!item.isObject()) throw Error("invalid_request", "Every edit must be an object");
    const auto o = item.toObject();
    AutomationPropertyEdit decoded_edit;
    decoded_edit.property = string(o, "property").toStdString();
    decoded_edit.reset = o.value("reset").toBool(false);
    if (decoded_edit.reset == o.contains("value")) throw Error("invalid_request", "An edit has either a value or reset: true");
    if (!decoded_edit.reset) decoded_edit.value = decoded(object(o, "value"));
    if (o.contains("mode"))
      decoded_edit.mode = token<PropertyEditMode>(o, "mode", std::array{"absolute", "add", "multiply"});
    for (const auto& key : o.keys())
      if (key != "property" && key != "value" && key != "reset" && key != "mode") throw Error("invalid_request", "Unknown edit field");
    result.push_back(std::move(decoded_edit));
  }
  return result;
}

QJsonObject edit(const QJsonObject& params, EditorServices& editor) {
  PropertyEditRequest request;
  request.targets = names(params, "targets", kPropertyTargets, true);
  request.edits = decode_edits(params, "edits");
  if (params.contains("frame") && !params.value("frame").isNull()) request.frame = number(params, "frame");
  if (params.contains("interpolation"))
    request.interpolation = std::array{AnimationInterpolation::step, AnimationInterpolation::linear, AnimationInterpolation::spline}
        [static_cast<std::size_t>(token<int>(params, "interpolation", std::array{"step", "linear", "spline"}))];
  if (params.contains("inapplicable"))
    request.inapplicable = token<InapplicableTargets>(params, "inapplicable", std::array{"skip", "refuse"});
  if (params.contains("space")) request.space = token<TransformSpace>(params, "space", std::array{"local", "world"});
  const auto native = editor.automation.edit_properties(state(object(params, "expected"), editor.automation.state()), request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return refused(result, native);
  QJsonArray changes;
  int applied{}, unchanged{}, skipped{};
  for (const auto& item : native.results) {
    const auto status = item.skipped ? "skipped" : item.change == AutomationChange::applied ? "applied" : "unchanged";
    (item.skipped ? skipped : item.change == AutomationChange::applied ? applied : unchanged) += 1;
    if (changes.size() == kReceiptResults) continue;
    QJsonObject entry{{"owner", text(item.owner.text())}, {"property", text(item.property)}, {"status", status}};
    if (!item.skipped) {
      entry["base_before"] = encoded(item.base_before);
      entry["base_after"] = encoded(item.base_after);
      entry["key"] = item.key ? QJsonValue(QJsonObject{{"track", text(item.key->track.text())}, {"key", text(item.key->key.text())}}) : QJsonValue();
    } else entry["reason"] = "not_applicable";
    changes.append(entry);
  }
  result["status"] = "committed"; result["committed"] = true;
  result["results"] = changes;
  result["results_truncated"] = native.results.size() > static_cast<std::size_t>(kReceiptResults);
  result["counts"] = QJsonObject{{"applied", applied}, {"unchanged", unchanged}, {"skipped", skipped}, {"refused", 0}};
  result["frame"] = request.frame ? QJsonValue(*request.frame) : QJsonValue();
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}

QJsonObject arrange(const QJsonObject& params, EditorServices& editor) {
  ArrangeRequest request;
  request.targets = names(params, "targets", kSelectionTargets, true);
  request.kind = token<ArrangeKind>(params, "kind", std::array{"align", "distribute", "transform"});
  if (request.kind == ArrangeKind::align) {
    request.edge = token<AlignmentEdge>(params, "edge",
        std::array{"left", "horizontal_center", "right", "top", "vertical_center", "bottom"});
    request.reference = token<AlignmentReference>(params, "reference", std::array{"selection", "artboard"});
  } else if (request.kind == ArrangeKind::distribute) {
    request.distribution = token<DistributionKind>(params, "distribution",
        std::array{"horizontal_centers", "vertical_centers", "horizontal_gaps", "vertical_gaps"});
  } else {
    request.operation = token<SelectionTransformOperation>(params, "operation",
        std::array{"mirror_horizontal", "mirror_vertical", "rotate_clockwise_90", "rotate_counterclockwise_90"});
  }
  const auto native = editor.automation.arrange(state(object(params, "expected"), editor.automation.state()), request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return refused(result, native);
  result["status"] = "committed"; result["committed"] = true;
  result["changed"] = native.history_recorded;
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}
// The Barcode settings of the applicable targets when they share one symbology.
const BarcodeIntent* shared_barcode(EditorServices& editor, std::string_view id,
                                    const std::vector<PropertyTargetState>& targets) {
  if (!id.starts_with("primitive.barcode.")) return nullptr;
  const BarcodeIntent* shared = nullptr;
  for (const auto& target : targets) {
    if (!target.applicable) continue;
    const auto* primitive = editor.session.document().find_primitive(target.owner);
    if (!primitive || primitive->kind != PrimitiveKind::barcode) continue;
    if (shared && shared->symbology != primitive->barcode.read().symbology) return nullptr;
    shared = &primitive->barcode.read();
  }
  return shared;
}
}  // namespace

QJsonObject describe_properties(EditorServices& editor, const QJsonObject& params) {
  const auto targets = names(params, "targets", kPropertyTargets, true);
  const auto properties = names(params, "properties", kPropertyNames, false);
  const auto prefix = params.contains("prefix") ? string(params, "prefix").toStdString() : std::string{};
  // SDK-2a: `frame` samples another frame without moving the playhead; `space: "world"` adds world transform values.
  std::optional<double> frame;
  if (params.contains("frame") && !params.value("frame").isNull()) frame = number(params, "frame");
  const auto space = params.contains("space") ? token<TransformSpace>(params, "space", std::array{"local", "world"})
                                              : TransformSpace::local;
  const auto native = editor.automation.describe_properties(targets, properties, prefix, frame, space);
  QJsonObject result{{"state", state(native.state)},
      {"consistency", frame ? "authored_base_and_sampled_frame" : "authored_base_and_latest_evaluated"},
      {"frame", frame ? QJsonValue(*frame) : QJsonValue()}};
  if (native.refusal) return refused(result, native);
  QJsonArray described;
  for (const auto& item : native.properties) {
    const auto& d = *item.definition;
    QJsonArray choices;
    for (const auto& choice : d.options)
      choices.append(QJsonObject{{"index", static_cast<double>(choice.index)}, {"value", text(choice.value)}, {"label", text(choice.label)}});
    double minimum = d.minimum;
    double maximum = d.maximum;
    auto label = text(item.label);
    // A Barcode's per-symbology options describe the values and name its targets' shared type uses.
    const auto* barcode = shared_barcode(editor, d.id, item.targets);
    if (const auto values = barcode ? barcode_option_values(d.id, *barcode) : std::nullopt) {
      label = text(barcode_property_label(d.id, *barcode));
      choices = {};
      for (const auto& choice : values->choices)
        choices.append(QJsonObject{{"index", choice.value}, {"value", text(choice.label)}, {"label", text(choice.label)}});
      minimum = std::min<double>(values->automatic, values->minimum);
      maximum = values->maximum;
    }
    QJsonObject entry{{"id", text(item.address)}, {"label", label}, {"type", type_name(d.type)},
        {"unit", text(d.unit)}, {"minimum", minimum}, {"maximum", maximum}, {"step", d.step},
        {"decimals", d.decimals}, {"display_scale", d.display_scale}, {"choices", choices},
        {"eligible", static_cast<int>(item.eligible)}, {"selected", static_cast<int>(targets.size())},
        {"partial", item.partial}, {"animatable", item.animatable}, {"keyed", static_cast<int>(item.keyed)},
        {"mixed", item.mixed}, {"common", encoded(item.common)},
        {"space", text(d.id).startsWith("transform.position") ? "local" : ""}};
    const bool world = space == TransformSpace::world && std::ranges::any_of(item.targets, [](const auto& t) { return t.world.has_value(); });
    if (world) entry["space"] = "world";
    if (!item.targets.empty()) {
      QJsonArray per_target;
      for (const auto& t : item.targets) {
        QJsonObject target{{"owner", text(t.owner.text())}, {"applicable", t.applicable},
            {"base", encoded(t.base)}, {"sampled", encoded(t.sampled)}, {"keyed", t.keyed}, {"track_enabled", t.track_enabled}};
        if (world) target["world"] = encoded(t.world);
        per_target.append(target);
      }
      entry["targets"] = per_target;
    }
    described.append(entry);
  }
  result["properties"] = described;
  result["truncated"] = native.truncated;
  return result;
}

bool creation_values(const QJsonObject& params, PropertyEditRequest& request) {
  if (!params.contains("values") || params.value("values").isNull()) return false;
  request.edits = decode_edits(params, "values");
  return true;
}

bool property_method(const QString& method) { return method == "preset_unpack" || method == "custom_interface_edit" || method == "property_edit" || method == "transform_arrange"; }

QJsonObject property_mutation(const QString& method, const QJsonObject& params, EditorServices& editor) {
  if (method == "preset_unpack") return unpack_preset(editor, params);
  if (method == "custom_interface_edit") return edit_custom_interface(editor, params);
  return method == "property_edit" ? edit(params, editor) : arrange(params, editor);
}
}  // namespace vecto_desktop::automation
