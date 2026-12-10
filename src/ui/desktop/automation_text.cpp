#include "automation_text.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_text.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/text_typography.hpp"
#include <QtCore/QJsonArray>
#include <array>
#include <cmath>

namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
// Receipts stay within the 16 KiB per-record retention reservation.
constexpr int kReceiptIds = 64, kReceiptRefusals = 48;
constexpr std::array kKinds{"create", "replace", "style"};
constexpr std::array kObjects{"point", "area", "artistic"};
constexpr std::array kSpaces{"world", "artboard"};
constexpr std::array kGroups{"toolbar", "character", "spacing", "paragraph", "advanced"};
constexpr std::array kStatuses{"ready", "no_results", "loading", "error"};

template <std::size_t N>
std::size_t token(const QJsonObject& o, const QString& key, const std::array<const char*, N>& tokens, std::size_t fallback) {
  if (!o.contains(key) || o.value(key).isNull()) return fallback;
  const auto value = string(o, key);
  for (std::size_t i = 0; i < N; ++i) if (value == tokens[i]) return i;
  throw Error("invalid_request", "Unknown enumeration token");
}
bool present(const QJsonObject& o, const QString& key) { return o.contains(key) && !o.value(key).isNull(); }
std::optional<double> optional_number(const QJsonObject& o, const QString& key) {
  return present(o, key) ? std::optional{number(o, key)} : std::nullopt;
}
// A code-point index or page bound: a nonnegative integer.
std::size_t index(const QJsonObject& o, const QString& key, std::size_t fallback = 0) {
  if (!present(o, key)) return fallback;
  const auto v = number(o, key);
  if (v < 0 || v > 1e9 || std::floor(v) != v) throw Error("invalid_request", "Indices are nonnegative integers");
  return static_cast<std::size_t>(v);
}
std::string content(const QJsonObject& o) {
  if (!o.value("content").isString()) throw Error("invalid_request", "content is a string");
  const auto utf8 = o.value("content").toString().toUtf8();
  return {utf8.constData(), static_cast<std::size_t>(utf8.size())};
}
QJsonValue plain(const TextTypographyValue& v) {
  if (const auto* n = std::get_if<double>(&v)) return *n;
  if (const auto* b = std::get_if<bool>(&v)) return *b;
  return text(std::get<std::string>(v));
}
QJsonObject font(const FontRequest& f) {
  return {{"family", text(f.family)}, {"style", text(f.style)}, {"weight", f.weight}, {"stretch", f.stretch}};
}
QJsonObject typography(const TextTypographyValues& values) {
  QJsonObject result;
  for (const auto& [name, v] : values) result[text(name)] = plain(v);
  return result;
}
QJsonObject style(const TextStyleOverride& s) {
  QJsonObject result;
  if (s.font) {
    QJsonObject f;
    if (s.font->family) f["family"] = text(*s.font->family);
    if (s.font->style) f["style"] = text(*s.font->style);
    if (s.font->weight) f["weight"] = *s.font->weight;
    if (s.font->stretch) f["stretch"] = *s.font->stretch;
    result["font"] = f;
  }
  if (s.size) result["size"] = *s.size;
  if (!s.typography.empty()) result["typography"] = typography(s.typography);
  if (s.color) result["color"] = value(*s.color);
  if (s.glyph_transform) {
    QJsonArray m;
    for (const auto c : *s.glyph_transform) m.append(c);
    result["glyph_transform"] = m;
  }
  return result;
}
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
}  // namespace

QJsonObject text_catalog() {
  QJsonArray properties;
  for (const auto& spec : text_typography_properties()) {
    const auto type = std::holds_alternative<double>(spec.initial) ? "number"
        : std::holds_alternative<bool>(spec.initial) ? "boolean" : "string";
    QJsonObject item{{"id", text(spec.id)}, {"label", text(spec.label)}, {"type", type},
                     {"group", kGroups[static_cast<std::size_t>(spec.group)]}, {"default", plain(spec.initial)},
                     {"paragraph", spec.paragraph}};
    if (std::holds_alternative<double>(spec.initial)) {
      item["minimum"] = spec.minimum; item["maximum"] = spec.maximum; item["step"] = spec.step;
    }
    if (!spec.choices.empty()) item["choices"] = QJsonArray::fromStringList(text(spec.choices).split('|'));
    properties.append(item);
  }
  return {{"properties", properties}, {"kinds", QJsonArray{"point", "area", "artistic"}}, {"index_unit", "code_point"}};
}

QJsonObject text_fonts(EditorServices& editor, const QJsonObject& params) {
  const auto query = present(params, "query") && params.value("query").isString() ? params.value("query").toString() : QString{};
  if (present(params, "query") && (!params.value("query").isString() || query.toUtf8().size() > 128))
    throw Error("invalid_request", "query is a string of at most 128 bytes");
  const auto limit = index(params, "limit", 100);
  if (limit < 1 || limit > kTextFontPage) throw Error("limit_exceeded", "A font page has 1 to 256 faces");
  const auto offset = index(params, "offset", 0);
  const auto utf8 = query.toUtf8();
  const auto native = editor.automation.text_fonts({utf8.constData(), static_cast<std::size_t>(utf8.size())}, offset, limit);
  QJsonArray faces;
  for (const auto& face : native.faces)
    faces.append(QJsonObject{{"family", text(face.family)}, {"style", text(face.style)}, {"weight", face.weight},
                             {"stretch", face.stretch}});
  return {{"status", kStatuses[static_cast<std::size_t>(native.status)]}, {"message", text(native.message)},
          {"faces", faces}, {"offset", static_cast<qint64>(offset)}, {"total", static_cast<qint64>(native.total)}};
}

QJsonObject describe_text(EditorServices& editor, const QJsonObject& params) {
  if (!params.value("targets").isArray()) throw Error("invalid_request", "targets is an array of IDs");
  const auto list = params.value("targets").toArray();
  if (list.size() > static_cast<qsizetype>(kTextTargets)) throw Error("limit_exceeded", "Name 1 to 16 targets");
  std::vector<std::string> targets;
  for (const auto& item : list) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 128)
      throw Error("invalid_request", "Every target is a bounded nonempty string");
    targets.push_back(item.toString().toStdString());
  }
  const auto native = editor.automation.describe_text(targets);
  QJsonObject result{{"state", state(native.state)}, {"consistency", "authored_base_values"}, {"index_unit", "code_point"}};
  if (native.refusal) return refused(result, native);
  const auto& document = editor.session.document();
  QJsonArray described;
  for (const auto& t : native.targets) {
    QJsonObject item{{"id", text(t.id.text())}, {"name", text(document.name_of(t.id))}, {"kind", text(t.kind)},
                     {"content", text(t.content)}, {"content_truncated", t.content_truncated},
                     {"length", static_cast<qint64>(t.length)}, {"utf8_bytes", static_cast<qint64>(t.bytes)},
                     {"font", font(t.font)}, {"size", t.size}, {"tracking", t.tracking}, {"leading", t.leading},
                     {"alignment", text(text_alignment_name(t.alignment))}, {"typography", typography(t.typography)}};
    if (t.kind == "area") item["frame"] = QJsonObject{{"width", t.frame_width}, {"height", t.frame_height}};
    if (t.path)
      item["path"] = QJsonObject{{"path", text(t.path->path.text())},
                                 {"contour", t.contour ? QJsonValue(text(t.contour->text())) : QJsonValue()},
                                 {"contour_index", static_cast<qint64>(t.path->contour)}, {"start", t.path->start},
                                 {"end", t.path->end}, {"normal_offset", t.path->normal_offset},
                                 {"flip_direction", t.path->flip_direction}, {"deform", t.path->deform}};
    QJsonArray spans, ranges, tracks;
    for (const auto& s : t.spans)
      spans.append(QJsonObject{{"start", static_cast<qint64>(s.start)}, {"end", static_cast<qint64>(s.end)}, {"style", style(s.style)}});
    for (const auto& r : t.ranges)
      ranges.append(QJsonObject{{"id", text(r.id)}, {"start", static_cast<qint64>(r.start)}, {"end", static_cast<qint64>(r.end)}});
    for (const auto& k : t.tracks)
      tracks.append(QJsonObject{{"property", text(k.property)}, {"enabled", k.enabled}, {"keys", static_cast<qint64>(k.keys)}});
    item["spans"] = spans;
    item["span_count"] = static_cast<qint64>(t.span_count);
    item["ranges"] = ranges;
    item["tracks"] = tracks;
    described.append(item);
  }
  result["targets"] = described;
  return result;
}

bool text_method(const QString& method) { return method == "text_edit"; }

QJsonObject text_mutation(const QJsonObject& params, EditorServices& editor) {
  TextEditRequest request;
  const auto kind = string(params, "kind");
  request.kind = static_cast<TextEditKind>(token(params, "kind", kKinds, 0));
  switch (request.kind) {
    case TextEditKind::create: {
      request.content = content(params);
      request.object = static_cast<TextObjectKind>(token(params, "text_kind", kObjects, 0));
      request.space = static_cast<TextSpace>(token(params, "space", kSpaces, 0));
      if (request.object == TextObjectKind::point) {
        const auto at = object(params, "position");
        request.position = {number(at, "x"), number(at, "y")};
      } else if (request.object == TextObjectKind::area) {
        const auto f = object(params, "frame");
        request.frame = {number(f, "x"), number(f, "y"), number(f, "width"), number(f, "height")};
      } else {
        request.path = string(params, "path").toStdString();
        if (present(params, "contour")) request.contour = string(params, "contour").toStdString();
        request.path_start = optional_number(params, "start").value_or(0.0);
      }
      if (present(params, "font")) {
        const auto f = object(params, "font");
        request.font = TextFontSpec{string(f, "family", 256).toStdString(),
                                    present(f, "style") ? std::optional{string(f, "style", 256).toStdString()} : std::nullopt,
                                    optional_number(f, "weight"), optional_number(f, "stretch")};
      }
      break;
    }
    case TextEditKind::replace:
      request.target = string(params, "target").toStdString();
      request.range = std::pair{index(params, "start"), index(params, "end")};
      request.content = content(params);
      break;
    case TextEditKind::style: {
      request.target = string(params, "target").toStdString();
      if (present(params, "start") != present(params, "end")) throw Error("invalid_request", "Give start and end, or neither");
      if (present(params, "start")) request.range = std::pair{index(params, "start"), index(params, "end")};
      if (!params.value("edits").isArray()) throw Error("invalid_request", "edits is an array of {property, value}");
      const auto edits = params.value("edits").toArray();
      if (edits.size() > static_cast<qsizetype>(kTextStyleEdits)) throw Error("limit_exceeded", "At most 32 typography edits");
      for (const auto& item : edits) {
        if (!item.isObject()) throw Error("invalid_request", "edits is an array of {property, value}");
        const auto edit = item.toObject();
        const auto v = edit.value("value");
        TextTypographyValue parsed;
        if (v.isBool()) parsed = v.toBool();
        else if (v.isDouble() && std::isfinite(v.toDouble())) parsed = v.toDouble();
        else if (v.isString() && v.toString().toUtf8().size() <= 256) parsed = v.toString().toStdString();
        else throw Error("invalid_request", "Typography values are numbers, Booleans or bounded strings");
        request.edits.emplace_back(string(edit, "property").toStdString(), std::move(parsed));
      }
      break;
    }
  }
  const auto native = editor.automation.edit_text(state(object(params, "expected"), editor.automation.state()), request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return refused(result, native);
  result["status"] = "committed"; result["committed"] = true;
  result["kind"] = kind;
  result["created"] = ids(native.created);
  result["created_count"] = static_cast<int>(native.created.size());
  result["selection"] = ids(native.selection);
  result["selection_count"] = static_cast<int>(native.selection.size());
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}
}  // namespace vecto_desktop::automation
