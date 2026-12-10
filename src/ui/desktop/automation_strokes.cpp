#include "automation_strokes.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_strokes.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QJsonArray>
#include <array>
#include <cmath>

namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
// Receipts stay within the 16 KiB per-record retention reservation.
constexpr int kReceiptIds = 64, kReceiptComponents = 32, kReceiptRefusals = 48;
constexpr std::array kKinds{"draw", "brush", "cleanup", "recognize", "pressure"};
constexpr std::array kModes{"pencil", "sculpt", "knife", "blob"};
constexpr std::array kSpaces{"world", "artboard"};

template <std::size_t N>
std::size_t token(const QJsonObject& o, const QString& key, const std::array<const char*, N>& tokens, std::size_t fallback) {
  if (!o.contains(key) || o.value(key).isNull()) return fallback;
  const auto value = string(o, key);
  for (std::size_t i = 0; i < N; ++i) if (value == tokens[i]) return i;
  throw Error("invalid_request", "Unknown enumeration token");
}
bool present(const QJsonObject& o, const QString& key) { return o.contains(key) && !o.value(key).isNull(); }
bool boolean(const QJsonObject& o, const QString& key, bool fallback) {
  if (!present(o, key)) return fallback;
  if (!o.value(key).isBool()) throw Error("invalid_request", "Expected a boolean");
  return o.value(key).toBool();
}
double number_or(const QJsonObject& o, const QString& key, double fallback) { return present(o, key) ? number(o, key) : fallback; }
std::optional<double> optional_number(const QJsonObject& o, const QString& key) {
  return present(o, key) ? std::optional{number(o, key)} : std::nullopt;
}
QJsonArray array(const QJsonObject& o, const QString& key, std::size_t limit, bool required = true) {
  if (!present(o, key) && !required) return {};
  if (!o.value(key).isArray()) throw Error("invalid_request", "Expected an array");
  const auto items = o.value(key).toArray();
  if (items.size() > static_cast<qsizetype>(limit)) throw Error("limit_exceeded", "Too many entries");
  return items;
}
QJsonObject entry(const QJsonValue& value) {
  if (!value.isObject()) throw Error("invalid_request", "Expected an array of objects");
  return value.toObject();
}
std::vector<std::string> strings(const QJsonObject& o, const QString& key, std::size_t limit, bool required = true) {
  std::vector<std::string> result;
  for (const auto& item : array(o, key, limit, required)) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 128)
      throw Error("invalid_request", "Every entry must be a bounded nonempty string");
    result.push_back(item.toString().toStdString());
  }
  return result;
}
QJsonArray ids(const std::vector<Uuid>& values) {
  QJsonArray result;
  for (const auto& id : values)
    if (result.size() < kReceiptIds) result.append(text(id.text()));
  return result;
}
QJsonValue plain(const AnimationValue& setting) {
  if (const auto* real = std::get_if<double>(&setting)) return *real;
  if (const auto* flag = std::get_if<bool>(&setting)) return *flag;
  if (const auto* name = std::get_if<std::string>(&setting)) return text(*name);
  return value(setting);
}
StrokeBrushSpec brush_of(const QJsonObject& o) {
  StrokeBrushSpec spec;
  spec.preset = string(o, "preset").toStdString();
  spec.width = optional_number(o, "width");
  if (!present(o, "settings")) return spec;
  if (!o.value("settings").isObject()) throw Error("invalid_request", "settings is an object of brush settings");
  const auto settings = o.value("settings").toObject();
  if (settings.size() > static_cast<qsizetype>(kStrokeSettings)) throw Error("limit_exceeded", "At most 32 brush settings");
  for (auto it = settings.begin(); it != settings.end(); ++it) {
    const auto& item = it.value();
    AnimationValue value;
    if (item.isBool()) value = item.toBool();
    else if (item.isDouble() && std::isfinite(item.toDouble())) value = item.toDouble();
    else if (item.isString() && item.toString().toUtf8().size() <= 64) value = item.toString().toStdString();
    else throw Error("invalid_request", "Brush settings are numbers, Booleans or mode names");
    spec.settings.emplace_back(it.key().toStdString(), std::move(value));
  }
  return spec;
}
PathPressureKnot knot_of(const QJsonObject& o) {
  PathPressureKnot knot;
  knot.position = number(o, "position");
  knot.pressure = number(o, "pressure");
  knot.tilt_x = number_or(o, "tilt_x", 0.0);
  knot.tilt_y = number_or(o, "tilt_y", 0.0);
  knot.velocity = number_or(o, "velocity", 0.0);
  knot.roll = number_or(o, "roll", 0.0);
  return knot;
}
QJsonObject knot(const PathPressureKnot& k) {
  return {{"position", k.position}, {"pressure", k.pressure}, {"tilt_x", k.tilt_x}, {"tilt_y", k.tilt_y},
          {"velocity", k.velocity}, {"roll", k.roll}};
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

QJsonObject stroke_catalog() {
  QJsonArray brushes;
  for (const auto& preset : AutomationCommands::stroke_catalog())
    brushes.append(QJsonObject{{"name", text(preset.name)}, {"category", text(preset.category)},
                               {"brush_family", text(preset.family)}, {"stroke_width", preset.width}});
  QJsonArray settings;
  for (const auto field : stroke_brush_fields()) settings.append(text(field));
  return {{"brushes", brushes}, {"settings", settings}, {"modes", QJsonArray{"pencil", "sculpt", "knife", "blob"}},
          {"library", "builtin"}};
}

QJsonObject describe_strokes(EditorServices& editor, const QJsonObject& params) {
  const auto native = editor.automation.describe_strokes(strings(params, "targets", kStrokeTargets));
  QJsonObject result{{"state", state(native.state)}, {"consistency", "authored_base_values"}};
  if (native.refusal) return refused(result, native);
  const auto& document = editor.session.document();
  QJsonArray described;
  for (const auto& target : native.targets) {
    QJsonObject item{{"id", text(target.id.text())}, {"name", text(document.name_of(target.id))}, {"curve", target.curve}};
    if (target.curve) {
      QJsonArray pressure;
      for (const auto& k : target.pressure) pressure.append(knot(k));
      item["pressure"] = pressure;
      item["pressure_count"] = static_cast<int>(target.pressure_count);
    }
    QJsonArray strokes;
    for (const auto& stroke : target.strokes) {
      QJsonObject settings;
      for (const auto& [name, value] : stroke.settings) settings[text(name)] = plain(value);
      strokes.append(QJsonObject{{"entry", text(stroke.entry.text())}, {"enabled", stroke.enabled}, {"settings", settings}});
    }
    item["strokes"] = strokes;
    described.append(item);
  }
  result["targets"] = described;
  return result;
}

bool stroke_method(const QString& method) { return method == "stroke_edit"; }

StrokeEditRequest stroke_request(const QJsonObject& params) {
  StrokeEditRequest request;
  request.kind = static_cast<StrokeEditKind>(token(params, "kind", kKinds, 0));
  if (present(params, "brush")) request.brush = brush_of(object(params, "brush"));
  switch (request.kind) {
    case StrokeEditKind::draw: {
      request.mode = static_cast<StrokeMode>(token(params, "mode", kModes, 0));
      request.space = static_cast<StrokeSpace>(token(params, "space", kSpaces, 0));
      request.zoom = number_or(params, "zoom", 1.0);
      request.smoothing = number_or(params, "smoothing", 50.0);
      request.close = boolean(params, "close", false);
      for (const auto& item : array(params, "samples", kStrokeSamples)) {
        const auto value = entry(item);
        request.samples.push_back({{number(value, "x"), number(value, "y")}, optional_number(value, "pressure"),
                                   number_or(value, "tilt_x", 0.0), number_or(value, "tilt_y", 0.0),
                                   number_or(value, "roll", 0.0), optional_number(value, "time")});
      }
      request.targets = strings(params, "targets", kStrokeTargets, false);
      if (present(params, "sculpt")) {
        const auto sculpt = object(params, "sculpt");
        request.sculpt = StrokeSculptSpec{string(sculpt, "owner").toStdString(), string(sculpt, "contour").toStdString(),
                                          string(sculpt, "segment").toStdString(), number(sculpt, "parameter")};
      }
      request.knife_width = number_or(params, "knife_width", 0.0);
      if (present(params, "blob")) {
        const auto blob = object(params, "blob");
        request.blob.size = number_or(blob, "size", request.blob.size);
        if (present(blob, "color")) {
          const auto color = object(blob, "color");
          const auto rgba = color.value("rgba").toArray();
          if (string(color, "encoding") != "srgb" || rgba.size() != 4)
            throw Error("invalid_request", "color is {encoding: srgb, rgba: [r, g, b, a]}");
          for (const auto& c : rgba)
            if (!c.isDouble()) throw Error("invalid_request", "Color components are numbers");
          request.blob.color = Color{rgba[0].toDouble(), rgba[1].toDouble(), rgba[2].toDouble(), rgba[3].toDouble()};
        }
        request.blob.pressure = boolean(blob, "pressure", request.blob.pressure);
        request.blob.erase = boolean(blob, "erase", false);
        request.blob.lock_to_selection = boolean(blob, "lock_to_selection", false);
      }
      break;
    }
    case StrokeEditKind::brush:
      for (const auto& item : array(params, "targets", kStrokeTargets)) {
        if (item.isString()) { request.entries.push_back({item.toString().toStdString(), {}}); continue; }
        const auto value = entry(item);
        request.entries.push_back({string(value, "target").toStdString(),
                                   present(value, "entry") ? string(value, "entry").toStdString() : std::string{}});
      }
      request.keep_width = boolean(params, "keep_width", false);
      break;
    case StrokeEditKind::cleanup:
      request.owner = string(params, "owner").toStdString();
      request.amount = number(params, "amount");
      request.corner_angle = optional_number(params, "corner_angle");
      request.zoom = number_or(params, "zoom", 1.0);
      for (const auto& item : array(params, "anchors", kPathAnchors, false)) {
        const auto value = entry(item);
        request.anchors.push_back({string(value, "contour").toStdString(), string(value, "anchor").toStdString()});
      }
      break;
    case StrokeEditKind::recognize:
      request.targets = strings(params, "targets", kStrokeTargets);
      break;
    case StrokeEditKind::pressure:
      request.owner = string(params, "owner").toStdString();
      for (const auto& item : array(params, "knots", kStrokePressureKnots)) request.knots.push_back(knot_of(entry(item)));
      break;
  }
  return request;
}

QJsonObject stroke_mutation(const QJsonObject& params, EditorServices& editor) {
  const auto kind = string(params, "kind");
  const auto request = stroke_request(params);
  const auto native = editor.automation.edit_strokes(state(object(params, "expected"), editor.automation.state()), request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return refused(result, native);
  result["status"] = "committed"; result["committed"] = true;
  result["kind"] = kind;
  result["created"] = ids(native.created);
  result["created_count"] = static_cast<int>(native.created.size());
  result["selection"] = ids(native.selection);
  result["selection_count"] = static_cast<int>(native.selection.size());
  QJsonArray components;
  for (const auto& ref : native.components)
    if (components.size() < kReceiptComponents)
      components.append(QJsonObject{{"owner", text(ref.owner.text())}, {"contour", text(ref.contour.text())},
                                    {"anchor", text(ref.anchor.text())}});
  result["components"] = components;
  result["components_count"] = static_cast<int>(native.components.size());
  result["message"] = text(native.message);
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}
}  // namespace vecto_desktop::automation
