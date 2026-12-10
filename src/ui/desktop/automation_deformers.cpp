#include "automation_deformers.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_deformers.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/envelope_coordinates.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QJsonArray>
#include <array>
#include <cmath>

namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
// Receipts stay within the 16 KiB per-record retention reservation.
constexpr int kReceiptIds = 64, kReceiptRefusals = 48;
constexpr std::array kKinds{"reset_targets", "grid_warp_knots", "noise_remap", "envelope_coordinates",
                            "envelope_reset_corner"};

std::vector<std::string> targets(const QJsonObject& o) {
  if (!o.value("targets").isArray()) throw Error("invalid_request", "Expected an array of IDs");
  const auto items = o.value("targets").toArray();
  if (items.size() > static_cast<qsizetype>(kDeformerEditTargets)) throw Error("limit_exceeded", "Too many targets");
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
QJsonObject point(Point value) { return {{"x", value.x}, {"y", value.y}}; }
QJsonValue rect(const std::optional<Rect>& value) {
  if (!value) return QJsonValue();
  return QJsonObject{{"x", value->x}, {"y", value->y}, {"width", value->width}, {"height", value->height}};
}
QJsonValue id_or_null(const std::optional<Uuid>& id) { return id ? QJsonValue(text(id->text())) : QJsonValue(); }

// Optional request fields: absent or null means "keep".
std::optional<Point> optional_point(const QJsonObject& o, const QString& key) {
  if (!o.contains(key) || o.value(key).isNull()) return std::nullopt;
  if (!o.value(key).isObject()) throw Error("invalid_request", "Points are {x, y} objects");
  const auto value = o.value(key).toObject();
  return Point{number(value, "x"), number(value, "y")};
}
std::optional<double> optional_number(const QJsonObject& o, const QString& key) {
  if (!o.contains(key) || o.value(key).isNull()) return std::nullopt;
  return number(o, key);
}
std::optional<bool> optional_bool(const QJsonObject& o, const QString& key) {
  if (!o.contains(key) || o.value(key).isNull()) return std::nullopt;
  if (!o.value(key).isBool()) throw Error("invalid_request", "Expected a boolean");
  return o.value(key).toBool();
}
QJsonArray objects(const QJsonObject& o, const QString& key, std::size_t limit) {
  if (!o.contains(key) || o.value(key).isNull()) return {};
  if (!o.value(key).isArray()) throw Error("invalid_request", "Expected an array of objects");
  const auto items = o.value(key).toArray();
  if (items.size() > static_cast<qsizetype>(limit)) throw Error("limit_exceeded", "Too many entries");
  for (const auto& item : items) if (!item.isObject()) throw Error("invalid_request", "Expected an array of objects");
  return items;
}

QJsonObject describe_one(const Document& document, const EvaluatedScene& scene, const AutomationState& current,
                         const DeformerDescription& target) {
  QJsonObject entry{{"id", text(target.id.text())}, {"name", name_of(document, target.id)},
      {"deformer", target.intent.has_value()}, {"enabled", target.enabled}};
  for (const auto* key : {"kind", "affects", "space_mode", "wave", "cage", "scope", "parent", "inputs", "stack", "index",
                          "output", "grid_warp", "noise", "envelope", "commands"})
    entry[key] = QJsonValue();
  if (!target.intent) return entry;
  const auto& bend = *target.intent;
  const auto listed = [&](const std::vector<Uuid>& ids, bool kinds) {
    QJsonArray result;
    for (const auto& id : ids) {
      QJsonObject item{{"id", text(id.text())}, {"name", name_of(document, id)},
                       {"enabled", document.enabled_of(id).value_or(true)}};
      if (kinds)
        if (const auto* sibling = document.find_bend(id))
          item["kind"] = text("modifier.deformer." + std::string(deformer_kind_name(sibling->kind)));
      result.append(item);
    }
    return result;
  };
  entry["kind"] = text(target.kind);
  const auto reason = deformer_material_mapping_reason(bend);
  entry["affects"] = QJsonObject{{"targets", text(deformer_targets_name(bend.targets))},
      {"default", text(deformer_targets_name(default_deformer_targets(bend.kind)))},
      {"material_mapping", QJsonObject{{"available", deformer_has_material_point_map(bend)},
                                       {"reason", reason.empty() ? QJsonValue() : QJsonValue(text(reason))}}}};
  if (bend.kind == DeformerKind::wave) {
    entry["space_mode"] = text(deformer_space_mode_name(bend.space_mode));
    entry["wave"] = QJsonObject{{"waveform", text(wave_waveform_name(bend.wave.waveform))},
        {"skew", bend.wave.skew}, {"roundness", bend.wave.roundness},
        {"fullness", bend.wave.fullness},
        {"bias", text(wave_bias_name(bend.wave.bias))}, {"whole_cycles", bend.wave.whole_cycles},
        {"amplitude", bend.amplitude}, {"frequency", bend.frequency}, {"phase", bend.phase}};
  }
  entry["cage"] = QJsonObject{{"width", bend.width}, {"height", bend.height}, {"space", "deformer_local"}};
  entry["scope"] = text(target.scope);
  entry["parent"] = id_or_null(target.parent);
  entry["inputs"] = listed(target.inputs, false);
  entry["input_count"] = static_cast<int>(target.input_count);
  entry["inputs_truncated"] = target.input_count > target.inputs.size();
  entry["stack"] = listed(target.stack, true);
  entry["stack_count"] = static_cast<int>(target.stack_count);
  entry["stack_truncated"] = target.stack_count > target.stack.size();
  entry["index"] = target.index ? QJsonValue(static_cast<int>(*target.index)) : QJsonValue();
  if (target.output_owner) {
    const auto output = generator_output(document, scene, *target.output_owner);
    entry["output"] = QJsonObject{{"owner", text(target.output_owner->text())},
        {"items", static_cast<int>(output.items)}, {"bounds", rect(output.bounds)}, {"frame", scene.playback.frame},
        {"pending", scene.document_generation != current.revision || scene.playback.frame != current.frame}};
  }
  if (bend.kind == DeformerKind::grid_warp) {
    QJsonArray knots;
    for (const auto& knot : bend.grid_knots)
      knots.append(QJsonObject{{"id", text(knot.id.text())}, {"position", point(knot.position)},
          {"handle_u", point(knot.handle_u)}, {"handle_v", point(knot.handle_v)}, {"linked", knot.linked}});
    entry["grid_warp"] = QJsonObject{{"columns", static_cast<int>(bend.grid_columns)},
        {"rows", static_cast<int>(bend.grid_rows)}, {"knots", knots}};
  }
  if (bend.kind == DeformerKind::noise) {
    QJsonArray remap;
    for (const auto& value : bend.noise.remap) {
      if (remap.size() == static_cast<qsizetype>(kDeformerRemapPoints)) break;
      remap.append(QJsonObject{{"id", text(value.id.text())}, {"position", value.position}, {"value", value.value},
          {"in_handle", point(value.in_handle)}, {"out_handle", point(value.out_handle)}, {"linked", value.tangents_linked}});
    }
    entry["noise"] = QJsonObject{{"remap", remap}, {"point_count", static_cast<int>(bend.noise.remap.size())},
        {"remap_truncated", bend.noise.remap.size() > kDeformerRemapPoints}};
  }
  if (bend.kind == DeformerKind::envelope) {
    QJsonArray corners;
    for (const auto& corner : bend.envelope_corners) corners.append(point(corner));
    entry["envelope"] = QJsonObject{{"coordinate_mode", text(envelope_coordinate_mode_name(bend.envelope_coordinate_mode))},
        {"interpolation", text(envelope_interpolation_name(bend.envelope_interpolation))}, {"corners", corners}};
  }
  entry["commands"] = QJsonObject{{"reset_targets", true}, {"grid_warp_knots", bend.kind == DeformerKind::grid_warp},
      {"noise_remap", bend.kind == DeformerKind::noise}, {"envelope", bend.kind == DeformerKind::envelope}};
  return entry;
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

QJsonObject describe_deformers(EditorServices& editor, const QJsonObject& params) {
  const auto native = editor.automation.describe_deformers(targets(params));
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

bool deformer_method(const QString& method) { return method == "deformer_edit"; }

QJsonObject deformer_mutation(const QJsonObject& params, EditorServices& editor) {
  DeformerEditRequest request;
  const auto kind = string(params, "kind");
  std::size_t index = kKinds.size();
  for (std::size_t i = 0; i < kKinds.size(); ++i) if (kind == kKinds[i]) index = i;
  if (index == kKinds.size()) throw Error("invalid_request", "Unknown deformer edit kind");
  request.kind = static_cast<DeformerEditKind>(index);
  request.targets = targets(params);
  for (const auto& item : objects(params, "knots", kDeformerKnotEdits)) {
    const auto knot = item.toObject();
    request.knots.push_back({string(knot, "id").toStdString(), optional_point(knot, "position"),
        optional_point(knot, "handle_u"), optional_point(knot, "handle_v"), optional_bool(knot, "linked"),
        optional_bool(knot, "reset").value_or(false)});
  }
  for (const auto& item : objects(params, "remap", kDeformerRemapPoints)) {
    const auto value = item.toObject();
    DeformerRemapPoint remap;
    if (value.contains("id") && !value.value("id").isNull()) remap.id = string(value, "id").toStdString();
    remap.position = optional_number(value, "position");
    remap.value = optional_number(value, "value");
    remap.in_handle = optional_point(value, "in_handle");
    remap.out_handle = optional_point(value, "out_handle");
    remap.linked = optional_bool(value, "linked");
    request.remap.push_back(std::move(remap));
  }
  request.replace_values = optional_bool(params, "replace_values").value_or(false);
  if (request.kind == DeformerEditKind::envelope_coordinates) {
    const auto mode = parse_envelope_coordinate_mode(string(params, "mode").toStdString());
    if (!mode) throw Error("invalid_request", "mode is normalized or destinations");
    request.mode = *mode;
  }
  if (request.kind == DeformerEditKind::envelope_reset_corner) {
    const auto component = number(params, "component");
    if (component < 0 || component > 7 || component != std::floor(component))
      throw Error("invalid_request", "component is an integer 0..7");
    request.component = static_cast<std::size_t>(component);
  }
  const auto native = editor.automation.edit_deformers(state(object(params, "expected"), editor.automation.state()), request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return refused(result, native);
  result["status"] = "committed"; result["committed"] = true;
  result["kind"] = kind;
  QJsonArray selection;
  for (const auto& id : native.selection)
    if (selection.size() < kReceiptIds) selection.append(text(id.text()));
  result["selection"] = selection;
  result["selection_count"] = static_cast<int>(native.selection.size());
  result["kept"] = request.kind == DeformerEditKind::envelope_coordinates ? QJsonValue(static_cast<int>(native.kept)) : QJsonValue();
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}
}  // namespace vecto_desktop::automation
