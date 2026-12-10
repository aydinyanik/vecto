#include "automation_drawings.hpp"
#include "automation_hierarchy.hpp"
#include "automation_paint.hpp"
#include "automation_protocol.hpp"
#include "automation_strokes.hpp"
#include "vecto/core/automation_drawings.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QJsonArray>
#include <array>
#include <cmath>

namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
// Receipts stay within the 16 KiB per-record retention reservation.
constexpr int kReceiptIds = 64, kReceiptRefusals = 48;
constexpr std::array kKinds{"new", "duplicate", "clear", "blank", "remove", "make_unique", "expose", "hold",
                            "length", "move", "merge", "expose_on", "insert_time", "delete_time", "draw",
                            "tween_create", "tween_remove", "tween_settings", "tween_copy", "tween_paste", "tween_link", "tween_unlink"};
constexpr std::array kStrokeKinds{"raster", "vector"};
constexpr std::array kRoles{"none", "key", "breakdown", "inbetween", "special"};
constexpr std::array kCelKinds{"paint_layer", "group", "other"};

template <std::size_t N>
std::size_t required(const QJsonObject& o, const QString& key, const std::array<const char*, N>& tokens) {
  if (!o.contains(key) || o.value(key).isNull()) throw Error("invalid_request", "A required kind token is missing");
  const auto value = string(o, key);
  for (std::size_t i = 0; i < N; ++i) if (value == tokens[i]) return i;
  throw Error("invalid_request", "Unknown enumeration token");
}
bool present(const QJsonObject& o, const QString& key) { return o.contains(key) && !o.value(key).isNull(); }
// A whole frame number (frames, starts and deltas); the native command bounds it.
std::int32_t integer(const QJsonObject& o, const QString& key, std::int32_t fallback) {
  if (!present(o, key)) return fallback;
  const auto value = number(o, key);
  if (std::floor(value) != value || std::abs(value) > 1e9) throw Error("invalid_request", "Expected a whole frame number");
  return static_cast<std::int32_t>(value);
}
QJsonValue id_or_null(const Uuid& id) { return id.text().empty() ? QJsonValue() : QJsonValue(text(id.text())); }
QJsonArray ids(const std::vector<Uuid>& values) {
  QJsonArray result;
  for (const auto& id : values)
    if (result.size() < kReceiptIds) result.append(text(id.text()));
  return result;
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
QJsonObject describe_one(const DrawingLayerDescription& d) {
  QJsonArray drawings;
  for (const auto& cel : d.drawings)
    drawings.append(QJsonObject{{"id", text(cel.id.text())}, {"name", text(cel.name)},
                                {"kind", kCelKinds[static_cast<std::size_t>(cel.kind)]},
                                {"role", kRoles[static_cast<std::size_t>(cel.role)]},
                                {"exposures", static_cast<int>(cel.exposures)}});
  QJsonArray exposures;
  for (const auto& e : d.exposures)
    exposures.append(QJsonObject{{"start", e.start}, {"end", e.end}, {"drawing", id_or_null(e.drawing)},
                                 {"tween", e.tween.has_value()}});
  QJsonArray tweens;
  for (const auto& t : d.tweens)
    tweens.append(QJsonObject{{"start", t.start}, {"end", t.end}, {"drawing_a", id_or_null(t.drawing_a)},
                              {"drawing_b", id_or_null(t.drawing_b)}, {"id", text(t.tween.id.text())}, {"live", t.live},
                              {"ease_out", t.tween.ease_out}, {"ease_in", t.tween.ease_in}, {"step", t.tween.step}, {"easing_layer", id_or_null(t.tween.easing_layer)}, {"easing_source", id_or_null(t.tween.easing_source)}});
  QJsonArray takes;
  for (const auto& take : d.takes) takes.append(text(take));
  return {{"id", text(d.id.text())}, {"name", text(d.name)}, {"frame", d.frame},
          {"exposed", d.exposed ? QJsonValue(text(d.exposed->text())) : QJsonValue()},
          {"drawings", drawings}, {"drawing_count", static_cast<int>(d.drawing_count)},
          {"exposures", exposures}, {"exposure_count", static_cast<int>(d.exposure_count)}, {"tweens", tweens},
          {"inbetween", d.inbetween ? QJsonValue(QJsonObject{{"start", d.inbetween->start},
                                                             {"progress", d.inbetween->progress}}) : QJsonValue()},
          {"takes", takes}, {"active_take", d.takes.empty() ? QJsonValue() : QJsonValue(text(d.active_take))},
          {"session_exposure", d.session_exposure}};
}
DrawingEditRequest drawing_request(const QJsonObject& params) {
  DrawingEditRequest request;
  request.kind = static_cast<DrawingEditKind>(required(params, "kind", kKinds));
  request.layer = string(params, "layer").toStdString();
  const bool starts_at = request.kind == DrawingEditKind::length || request.kind == DrawingEditKind::move ||
                         request.kind == DrawingEditKind::tween_create || request.kind == DrawingEditKind::tween_remove || request.kind == DrawingEditKind::tween_copy;
  request.frame = integer(params, starts_at ? QStringLiteral("start") : QStringLiteral("frame"), 0);
  if (request.kind == DrawingEditKind::tween_settings || request.kind == DrawingEditKind::tween_paste ||
      request.kind == DrawingEditKind::tween_link || request.kind == DrawingEditKind::tween_unlink) {
    // API-038: the spans' key cel A starts and the settings given (absent ones keep each span's own).
    if (!params.value("starts").isArray()) throw Error("invalid_request", "starts is an array of exposure starts");
    const auto starts = params.value("starts").toArray();
    if (starts.size() > static_cast<qsizetype>(kDrawingTweenSpans)) throw Error("limit_exceeded", "Name 1 to 64 tween spans");
    for (const auto& item : starts) {
      const auto value = item.toDouble(0.5);
      if (!item.isDouble() || std::floor(value) != value || std::abs(value) > 1e9)
        throw Error("invalid_request", "Expected a whole frame number");
      request.starts.push_back(static_cast<std::int32_t>(value));
    }
    if (present(params, "ease_out")) request.ease_out = number(params, "ease_out");
    if (present(params, "ease_in")) request.ease_in = number(params, "ease_in");
    if (present(params, "step")) request.step = integer(params, "step", 1);
  }
  if (request.kind == DrawingEditKind::tween_link) {
    request.source_layer = string(params, "source_layer").toStdString();
    request.source_start = integer(params, "source_start", 0);
  }
  request.frames = integer(params, "frames", 1);
  request.delta = integer(params, "delta", 0);
  if (present(params, "copy")) {
    if (!params.value("copy").isBool()) throw Error("invalid_request", "copy is a boolean");
    request.copy = params.value("copy").toBool();
  }
  if (request.kind == DrawingEditKind::expose) request.drawing = string(params, "drawing").toStdString();
  if (request.kind == DrawingEditKind::draw) {
    // The stroke's own parameters are API-021's raster stroke or API-012's Pencil stroke.
    auto stroke = params;
    if (required(params, "stroke", kStrokeKinds) == 0) {
      stroke["kind"] = "stroke";
      request.raster = paint_edit_request(stroke);
    } else {
      stroke["kind"] = "draw";
      stroke["mode"] = "pencil";
      request.vector = stroke_request(stroke);
    }
  }
  return request;
}
}  // namespace

QJsonObject describe_drawings(EditorServices& editor, const QJsonObject& params) {
  std::vector<std::string> layers;
  if (!params.value("layers").isArray()) throw Error("invalid_request", "layers is an array of Drawing Layer IDs");
  const auto items = params.value("layers").toArray();
  if (items.size() > static_cast<qsizetype>(kDrawingTargets)) throw Error("limit_exceeded", "Name 1 to 16 Drawing Layers");
  for (const auto& item : items) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 128)
      throw Error("invalid_request", "Every layer must be a bounded nonempty string");
    layers.push_back(item.toString().toStdString());
  }
  std::optional<std::int32_t> frame;
  if (present(params, "frame")) frame = integer(params, "frame", 0);
  const auto native = editor.automation.describe_drawings(layers, frame);
  QJsonObject result{{"state", state(native.state)}, {"consistency", "authored_base_values"}};
  if (native.refusal) return refused(result, native);
  QJsonArray described;
  for (const auto& d : native.layers) described.append(describe_one(d));
  result["layers"] = described;
  return result;
}

bool drawing_method(const QString& method) { return method == "drawing_create" || method == "drawing_edit"; }

QJsonObject drawing_mutation(const QString& method, const QJsonObject& params, EditorServices& editor) {
  const auto expected = state(object(params, "expected"), editor.automation.state());
  if (method == "drawing_create")
    return hierarchy_receipt(editor.automation.create_drawing_layer(expected, creation_context(params, 0)), editor);
  const auto request = drawing_request(params);
  const auto native = editor.automation.edit_drawings(expected, request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return refused(result, native);
  result["status"] = "committed"; result["committed"] = true;
  result["kind"] = kKinds[static_cast<std::size_t>(request.kind)];
  result["created"] = ids(native.created);
  result["created_count"] = static_cast<int>(native.created.size());
  result["selection"] = ids(native.selection);
  result["selection_count"] = static_cast<int>(native.selection.size());
  result["message"] = text(native.message);
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}
}  // namespace vecto_desktop::automation
