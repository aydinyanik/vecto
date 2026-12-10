#include "automation_swatches.hpp"
#include "automation_appearance.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_libraries.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QJsonArray>
#include <array>
#include <cmath>

namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
constexpr int kReceiptRefusals = 48;
constexpr std::array kKinds{"create", "create_group", "rename", "rename_group", "collapse_group", "duplicate", "move",
    "remove", "remove_group", "set_type", "edit", "apply", "make_unique", "replace", "convert", "sort", "import_ase",
    "export_ase", "link_colors"};
constexpr std::array kModes{"automatic", "copy", "link"};
constexpr std::array kSorts{"manual", "hue", "luma", "hue_then_luma"};

template <std::size_t N>
std::size_t token(const QJsonObject& o, const QString& key, const std::array<const char*, N>& tokens) {
  const auto value = string(o, key, 32);
  for (std::size_t i = 0; i < N; ++i) if (value == tokens[i]) return i;
  throw Error("invalid_request", ("Unknown enumeration token for " + key.toStdString()).c_str());
}
bool present(const QJsonObject& o, const QString& key) { return o.contains(key) && !o.value(key).isNull(); }
std::vector<std::string> ids(const QJsonObject& o, const QString& key, std::size_t limit) {
  if (!present(o, key)) return {};
  if (!o.value(key).isArray()) throw Error("invalid_request", (key.toStdString() + " is an array of IDs").c_str());
  const auto items = o.value(key).toArray();
  if (items.size() > static_cast<qsizetype>(limit)) throw Error("limit_exceeded", ("Too many IDs in " + key.toStdString()).c_str());
  std::vector<std::string> result;
  for (const auto& item : items) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 128)
      throw Error("invalid_request", "Every ID must be a bounded nonempty string");
    result.push_back(item.toString().toStdString());
  }
  return result;
}
QJsonValue color_json(const Color& color) { return value(color); }
QJsonObject refused(QJsonObject result, const std::optional<LifecycleRefusal>& refusal,
                    const std::vector<PropertyTargetRefusal>& targets) {
  result["error"] = QJsonObject{{"code", text(refusal->code)}, {"message", text(refusal->message)}};
  if (!targets.empty()) {
    QJsonArray items;
    for (const auto& item : targets) {
      if (items.size() == kReceiptRefusals) break;
      QJsonObject entry{{"target", text(item.target)}, {"code", text(item.code)}};
      if (!item.property.empty()) entry["entry"] = text(item.property);
      items.append(entry);
    }
    result["refused"] = items;
    result["refused_count"] = static_cast<int>(targets.size());
  }
  return result;
}
std::vector<GradientStop> stops(const QJsonObject& params) {
  if (!params.value("stops").isArray()) throw Error("invalid_request", "stops is an array of {offset, color}");
  const auto list = params.value("stops").toArray();
  if (list.size() > static_cast<qsizetype>(kSwatchStops)) throw Error("limit_exceeded", "At most 256 stops");
  std::vector<GradientStop> result;
  for (const auto& item : list) {
    if (!item.isObject()) throw Error("invalid_request", "stops is an array of {offset, color}");
    const auto stop = item.toObject();
    result.push_back({{}, number(stop, "offset"), protocol_color(stop.value("color"))});
    read_gradient_stop_shape(stop, result.back());
  }
  return result;
}
std::filesystem::path path_of(const QJsonObject& o) {
  const auto value = o.value("path");
  if (!value.isString() || value.toString().isEmpty() || value.toString().toUtf8().size() > 4096)
    throw Error("invalid_request", "path is a nonempty string of at most 4096 bytes");
  return std::filesystem::path(value.toString().toStdU16String());
}
}  // namespace

QJsonObject describe_swatches(EditorServices& editor, const QJsonObject& params) {
  const auto requested = ids(params, "swatches", kSwatchDescribed);
  const auto native = editor.automation.describe_swatches(requested);
  QJsonObject result{{"state", state(native.state)}, {"consistency", "authored_base_values"}};
  if (native.refusal) return refused(result, native.refusal, native.refused);
  QJsonArray groups, swatches, recent, colors;
  for (const auto* group : native.groups)
    groups.append(QJsonObject{{"id", text(group->id.text())}, {"name", text(group->name)}, {"collapsed", group->collapsed}});
  for (const auto& item : native.swatches) {
    const auto& swatch = *item.swatch;
    QJsonArray used_by, swatch_stops;
    for (const auto& id : item.used_by) used_by.append(text(id.text()));
    for (const auto& stop : swatch.stops) {
      QJsonObject described{{"id", text(stop.id.text())}, {"offset", stop.offset}, {"color", color_json(stop.color)}};
      write_gradient_stop_shape(described, stop);
      swatch_stops.append(described);
    }
    const bool gradient = swatch.kind == SwatchKind::gradient;
    swatches.append(QJsonObject{{"id", text(swatch.id.text())}, {"name", text(swatch.name)},
        {"type", text(swatch_type_name(swatch.type))}, {"kind", text(swatch_kind_name(swatch.kind))},
        {"group", swatch.group.text().empty() ? QJsonValue() : QJsonValue(text(swatch.group.text()))},
        {"index", static_cast<qint64>(item.index)}, {"color", gradient ? QJsonValue() : color_json(swatch.color)},
        {"stops", gradient ? QJsonValue(swatch_stops) : QJsonValue()}, {"uses", static_cast<qint64>(item.uses)},
        {"used_by", used_by}, {"animated", item.animated},
        {"library", swatch.source ? QJsonValue(text(swatch.source->library)) : QJsonValue()}});
  }
  for (const auto& color : native.recent) recent.append(color_json(color));
  for (const auto& color : native.document_colors) colors.append(color_json(color));
  result["groups"] = groups;
  result["swatches"] = swatches;
  result["truncated"] = native.truncated;
  result["recent"] = recent;
  result["document_colors"] = colors;
  return result;
}

bool swatch_method(const QString& method) { return method == "swatch_edit"; }

QJsonObject swatch_mutation(const QJsonObject& params, EditorServices& editor) {
  SwatchEditRequest request;
  const auto kind = string(params, "kind", 32);
  request.kind = static_cast<SwatchEditKind>(token(params, "kind", kKinds));
  request.swatches = ids(params, "swatches", kSwatchTargets);
  if (present(params, "group")) request.group = string(params, "group").toStdString();
  if (present(params, "name")) request.name = string(params, "name", static_cast<int>(kSwatchNameBytes) + 1).toStdString();
  if (present(params, "to")) request.to = string(params, "to").toStdString();
  if (present(params, "type")) {
    const auto type = parse_swatch_type(string(params, "type", 16).toStdString());
    if (!type) throw Error("invalid_request", "type is global, plain or spot");
    request.type = *type;
  }
  if (present(params, "color")) request.color = protocol_color(params.value("color"));
  if (present(params, "stops")) request.stops = stops(params);
  if (present(params, "index")) {
    const auto at = number(params, "index");
    if (at < 0 || at > 1e9 || std::floor(at) != at) throw Error("invalid_request", "index is a nonnegative integer");
    request.index = static_cast<std::size_t>(at);
  }
  for (const auto* flag : {"collapsed", "delete_members", "overwrite"})
    if (present(params, flag)) request.flag = params.value(flag).toBool();
  if (present(params, "entries")) {
    if (!params.value("entries").isArray()) throw Error("invalid_request", "entries is an array of {target, entry, stop?}");
    const auto entries = params.value("entries").toArray();
    if (entries.size() > static_cast<qsizetype>(kSwatchTargets)) throw Error("limit_exceeded", "Name 1 to 64 entries");
    for (const auto& item : entries) {
      if (!item.isObject()) throw Error("invalid_request", "entries is an array of {target, entry, stop?}");
      const auto ref = item.toObject();
      request.entries.push_back({string(ref, "target").toStdString(), string(ref, "entry").toStdString(),
                                 present(ref, "stop") ? string(ref, "stop").toStdString() : std::string{}});
    }
  }
  if (present(params, "mode")) request.mode = static_cast<SwatchApplyMode>(token(params, "mode", kModes));
  if (present(params, "order")) request.sort = static_cast<SwatchSort>(token(params, "order", kSorts));
  if (request.kind == SwatchEditKind::import_ase || request.kind == SwatchEditKind::export_ase) request.path = path_of(params);
  const auto native = editor.automation.edit_swatches(state(object(params, "expected"), editor.automation.state()), request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return refused(result, native.refusal, native.refused);
  QJsonArray created;
  for (const auto& id : native.created) created.append(text(id.text()));
  const bool changed = native.history_recorded || request.kind == SwatchEditKind::export_ase;
  result["status"] = changed ? "committed" : "unchanged";
  result["committed"] = true;
  result["kind"] = kind;
  result["created"] = created;
  result["message"] = text(native.message);
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  if (request.kind == SwatchEditKind::export_ase)
    result["file"] = QJsonObject{{"path", QString::fromStdU16String(request.path.u16string())},
        {"bytes", static_cast<qint64>(native.bytes)}, {"exported", static_cast<qint64>(native.exported)},
        {"skipped_gradients", static_cast<qint64>(native.skipped_gradients)},
        {"animated", static_cast<qint64>(native.animated)}, {"translucent", static_cast<qint64>(native.translucent)}};
  return result;
}
}  // namespace vecto_desktop::automation
