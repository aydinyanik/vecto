#include "automation_query.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_types.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QByteArray>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
constexpr qsizetype kNameBytes = 256;
constexpr int kContours = 64;
// Receipts stay within the 16 KiB per-record retention reservation.
constexpr int kReceiptIds = 128, kReceiptRefusals = 48;

QJsonValue id_value(const std::optional<Uuid>& id) { return id ? QJsonValue(text(id->text())) : QJsonValue(); }

QString bounded_name(std::string_view name, bool& truncated) {
  auto result = text(name);
  truncated = false;
  while (result.toUtf8().size() > kNameBytes) { result.chop(1); truncated = true; }
  return result;
}

int bounded(const QJsonObject& o, const QString& key, int fallback, int maximum) {
  if (!o.contains(key)) return fallback;
  const auto n = number(o, key);
  if (std::floor(n) != n || n < 1 || n > maximum) throw Error("limit_exceeded", "Page size is outside the advertised limit");
  return static_cast<int>(n);
}

QString kind_name(const Document& d, const Uuid& id, NodeKind kind) {
  // Stable catalog tokens (rectangle, speech_bubble, …), never the translatable labels.
  if (const auto* primitive = d.find_primitive(id))
    for (const auto& type : kPrimitiveTypes) if (type.kind == primitive->kind) return text(type.id);
  switch (kind) {
    case NodeKind::text: return "text";
    case NodeKind::group: return "group";
    case NodeKind::instance: return "instance";
    case NodeKind::bend: return "deformer";
    case NodeKind::boolean_compound: return "boolean";
    case NodeKind::path: return "path";
    case NodeKind::generate_modifier: return "modifier";
    case NodeKind::effector: return "effector";
    case NodeKind::field: return "field";
    case NodeKind::blend: return "blend";
    case NodeKind::point_cloud: return "point_cloud";
    case NodeKind::physics_constraint: return "physics_constraint";
    case NodeKind::image: return "image";
    case NodeKind::physics_force: return "physics_force";
    case NodeKind::point_generator: return "point_generator";
    case NodeKind::layout: return "layout";
    case NodeKind::paint_layer: return "paint_layer";
    case NodeKind::mask: return "mask";
    case NodeKind::spline_3d: return "spline_3d";
    default: return "object";
  }
}

QString visibility_name(std::optional<Visibility> v) {
  if (!v || *v == Visibility::inherit) return "inherit";
  return *v == Visibility::on ? "on" : "off";
}

// Scope key and the authored entries it addresses, in Object Manager (preorder) order.
struct Entry final { Uuid id; int depth{}; };
struct Scope final {
  QString scope, parent, key;
  std::vector<Entry> entries;
  bool artboards{};
};

Scope resolve(const Document& d, const QJsonObject& o) {
  Scope result;
  result.scope = o.contains("scope") ? string(o, "scope") : QString("subtree");
  if (o.contains("parent") && !o.value("parent").isNull()) result.parent = string(o, "parent");
  result.key = result.scope + '|' + result.parent;
  if (result.scope == "artboards") {
    if (!result.parent.isEmpty()) throw Error("invalid_request", "Artboard listing takes no parent");
    result.artboards = true;
    return result;
  }
  const bool children = result.scope == "children";
  if (!children && result.scope != "subtree") throw Error("invalid_request", "Use scope artboards, children or subtree");
  if (children && result.parent.isEmpty()) throw Error("invalid_request", "Children require an explicit parent");
  const auto add = [&](auto&& self, const Uuid& id, int depth) -> void {
    result.entries.push_back({id, depth});
    if (children) return;
    if (const auto* nested = d.children_of(id))
      for (const auto& child : *nested) self(self, child, depth + 1);
  };
  const auto expand = [&](const std::vector<Uuid>& roots, int depth) { for (const auto& id : roots) add(add, id, depth); };
  if (result.parent.isEmpty()) {
    for (const auto& board : d.artboards()) expand(board.children, 0);
    return result;
  }
  const auto wanted = result.parent.toStdString();
  // Resolve existing IDs rather than interning untrusted strings in the process-wide table.
  for (const auto& board : d.artboards())
    if (board.id.text() == wanted) { expand(board.children, 0); return result; }
  const auto order = d.visible_order();
  const auto found = std::ranges::find_if(order, [&](const Uuid& id) { return id.text() == wanted; });
  if (found == order.end()) throw Error("not_found", "Query parent does not exist in this snapshot");
  int depth = 1;
  for (auto up = d.parent_of(*found); up; up = d.parent_of(*up)) ++depth;
  if (const auto* nested = d.children_of(*found)) expand(*nested, depth);
  return result;
}

QByteArray cursor_payload(const AutomationState& s, const QString& key, qsizetype offset) {
  return QJsonDocument(QJsonObject{{"d", text(s.document.text())}, {"s", QString::number(s.session)},
      {"r", QString::number(s.restoration)}, {"v", QString::number(s.revision)},
      {"g", QString::number(s.selection)}, {"q", key}, {"o", static_cast<double>(offset)}}).toJson(QJsonDocument::Compact);
}

QString encode_cursor(const AutomationState& s, const QString& key, qsizetype offset) {
  return QString::fromLatin1(cursor_payload(s, key, offset).toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

qsizetype decode_cursor(const QString& cursor, const AutomationState& s, const QString& key, qsizetype total) {
  const auto decoded = QByteArray::fromBase64Encoding(cursor.toLatin1(), QByteArray::Base64UrlEncoding | QByteArray::AbortOnBase64DecodingErrors);
  const auto json = decoded ? QJsonDocument::fromJson(*decoded) : QJsonDocument();
  if (!json.isObject()) throw Error("invalid_request", "Unrecognized query cursor");
  const auto o = json.object();
  const auto offset = o.value("o").toDouble(-1);
  if (o.value("q").toString() != key) throw Error("invalid_request", "The cursor belongs to a different query scope");
  if (o.value("d").toString() != text(s.document.text()) || o.value("s").toString() != QString::number(s.session) ||
      o.value("r").toString() != QString::number(s.restoration) || o.value("v").toString() != QString::number(s.revision) ||
      o.value("g").toString() != QString::number(s.selection))
    throw Error("stale_context", "The document or selection changed since this cursor was issued; restart the query");
  if (std::floor(offset) != offset || offset < 1 || offset >= static_cast<double>(total))
    throw Error("invalid_request", "Unrecognized query cursor");
  return static_cast<qsizetype>(offset);
}

QJsonObject node_record(const Document& d, const SelectionState& selection, const Entry& entry) {
  const auto& id = entry.id;
  const auto kind = d.node_kind(id);
  bool truncated{};
  const auto locks = d.locks_of(id).value_or(LockScopes{});
  const auto* children = d.children_of(id);
  const auto* board = d.owning_artboard(id);
  QJsonObject record{{"id", text(id.text())}, {"kind", kind ? kind_name(d, id, *kind) : QString("object")},
      {"name", bounded_name(d.name_of(id), truncated)}, {"parent", id_value(d.parent_of(id))},
      {"artboard", board ? QJsonValue(text(board->id.text())) : QJsonValue()}, {"depth", entry.depth},
      {"children", children ? static_cast<int>(children->size()) : 0},
      {"enabled", d.enabled_of(id) ? QJsonValue(*d.enabled_of(id)) : QJsonValue()},
      {"visibility", visibility_name(d.visibility_of(id))}, {"visible", d.effective_visibility(id)},
      {"locks", QJsonObject{{"selection", locks.contains(LockScope::selection)}, {"transform", locks.contains(LockScope::transform)},
          {"hierarchy", locks.contains(LockScope::hierarchy)}, {"full_branch", locks.contains(LockScope::full_branch)},
          {"alpha", locks.protects_alpha()}}},
      {"selection_locked", d.effective_lock(id, LockScope::selection)},
      {"selected", std::ranges::find(selection.ordered, id) != selection.ordered.end()},
      {"primary", selection.primary == id}};
  if (truncated) record["name_truncated"] = true;
  // SDK-1: the precise creation-catalog type (coarse kind when no catalog names it) and the SDK family.
  const auto type = automation_node_type(d, id);
  record["type"] = type.type.empty() ? record["kind"] : QJsonValue(text(type.type));
  record["family"] = text(type.family);
  if (const auto* primitive = d.find_primitive(id); primitive && primitive->kind == PrimitiveKind::material) {
    record["output_size"] = static_cast<int>(primitive->material_output_size);  // MAT-013
    record["preview_size"] = static_cast<int>(primitive->material_preview_size);  // 0: the Output Size
    // SG-007: edited through the generic property path (primitive.material.displacement_*).
    record["displacement_scale"] = primitive->material_displacement_scale;
    record["displacement_midlevel"] = primitive->material_displacement_midlevel;
  }
  if (const auto* path = d.find_path(id)) {
    // Component inspection: the contours (with anchor counts) this path owns.
    QJsonArray contours;
    for (const auto& contour : path->contours) {
      if (contours.size() == kContours) break;
      contours.append(QJsonObject{{"id", text(contour.id.text())}, {"closed", contour.closed},
          {"anchors", static_cast<int>(contour.anchors.size())}});
    }
    record["contours"] = contours;
    record["contour_count"] = static_cast<int>(path->contours.size());
  }
  return record;
}

std::uint64_t counter(const QJsonObject& o, const QString& key) {
  const auto s = string(o, key, 20);
  bool ok{};
  const auto n = s.toULongLong(&ok);
  if (!ok || QString::number(n) != s) throw Error("invalid_request", "Expected a decimal generation string");
  return n;
}

void strings(const QJsonObject& o, const QString& key, std::vector<std::string>& out) {
  if (!o.value(key).isArray()) throw Error("invalid_request", "targets must be an array of node IDs");
  const auto input = o.value(key).toArray();
  if (input.size() > static_cast<qsizetype>(kSelectionTargets)) throw Error("limit_exceeded", "A selection edit names at most 256 targets");
  for (const auto& item : input) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 128)
      throw Error("invalid_request", "Every target must be a bounded node ID string");
    out.push_back(item.toString().toStdString());
  }
}

QJsonArray ids(const std::vector<Uuid>& values) {
  QJsonArray result;
  for (const auto& id : values) {
    if (result.size() == kReceiptIds) break;
    result.append(text(id.text()));
  }
  return result;
}
}  // namespace

QJsonObject query(EditorServices& editor, const QJsonObject& o) {
  if (!editor.session.document_open()) throw Error("document_closed", "No document is open");
  const auto& d = editor.session.document();
  const auto current = editor.automation.state();
  const auto limit = bounded(o, "limit", 100, kQueryPageItems);
  auto scope = resolve(d, o);
  const auto total = scope.artboards ? static_cast<qsizetype>(d.artboards().size()) : static_cast<qsizetype>(scope.entries.size());
  const qsizetype offset = o.contains("cursor") && !o.value("cursor").isNull()
      ? decode_cursor(string(o, "cursor", 512), current, scope.key, total) : 0;
  const auto end = std::min<qsizetype>(total, offset + limit);
  QJsonArray items;
  for (auto index = offset; index < end; ++index) {
    if (scope.artboards) {
      const auto& board = d.artboards()[static_cast<std::size_t>(index)];
      bool truncated{};
      QJsonObject record{{"id", text(board.id.text())}, {"kind", "artboard"}, {"name", bounded_name(board.name, truncated)},
          {"width", board.width}, {"height", board.height}, {"children", static_cast<int>(board.children.size())},
          {"active", board.id == current.artboard},
          {"seamless", text(artboard_seamless_name(board.seamless))},
          // The artboard grid: its canvas position and the document's columns.
          {"x", board.transform.position.x}, {"y", board.transform.position.y},
          {"grid_columns", d.artboard_columns()}};
      if (truncated) record["name_truncated"] = true;
      items.append(record);
    } else items.append(node_record(d, editor.session.selection(), scope.entries[static_cast<std::size_t>(index)]));
  }
  return {{"consistency", "authored"}, {"state", state(current)}, {"scope", scope.scope},
      {"parent", scope.parent.isEmpty() ? QJsonValue() : QJsonValue(scope.parent)},
      {"total", static_cast<double>(total)}, {"offset", static_cast<double>(offset)}, {"items", items},
      {"next_cursor", end < total ? QJsonValue(encode_cursor(current, scope.key, end)) : QJsonValue()}};
}

QJsonObject changes(EditorServices& editor, const QJsonObject& o) {
  if (!editor.session.document_open()) throw Error("document_closed", "No document is open");
  const auto since = object(o, "since");
  const auto limit = bounded(o, "limit", 500, kChangeRecords);
  const auto current = editor.automation.state();
  const auto& d = editor.session.document();
  const auto revision = counter(since, "revision");
  QString reason;
  std::optional<RevisionChanges> found;
  if (string(since, "document") != text(current.document.text()) || counter(since, "session") != current.session)
    reason = "document_replaced";
  else if (counter(since, "restoration") != current.restoration) reason = "history_restored";
  else if (revision > current.revision) reason = "future_watermark";
  else if (!(found = d.changes_since(revision))) reason = "log_gap";
  QJsonArray records;
  bool truncated{};
  if (found) {
    for (const auto& id : found->nodes) {
      if (records.size() == limit) { truncated = true; break; }
      records.append(QJsonObject{{"id", text(id.text())}, {"exists", d.contains_node(id)}});
    }
  }
  return {{"current", state(current)}, {"covered", static_cast<bool>(found)},
      {"complete", found && !truncated}, {"reason", reason.isEmpty() ? QJsonValue() : QJsonValue(reason)},
      {"changes", records}, {"truncated", truncated},
      {"unattributed", found && found->unattributed}, {"affects_geometry", found && found->affects_geometry}};
}

bool selection_method(const QString& method) {
  return method == "selection_replace" || method == "selection_add" || method == "selection_toggle" ||
      method == "selection_clear" || method == "selection_primary";
}

QJsonObject selection_edit(const QString& method, const QJsonObject& params, EditorServices& editor) {
  const auto kind = method == "selection_replace" ? SelectionEditKind::replace
      : method == "selection_add" ? SelectionEditKind::add : method == "selection_toggle" ? SelectionEditKind::toggle
      : method == "selection_clear" ? SelectionEditKind::clear : SelectionEditKind::primary;
  std::vector<std::string> targets;
  std::optional<std::string> primary;
  if (kind == SelectionEditKind::primary) targets.push_back(string(params, "target").toStdString());
  else if (kind != SelectionEditKind::clear) strings(params, "targets", targets);
  if (params.contains("primary") && !params.value("primary").isNull()) primary = string(params, "primary").toStdString();
  const auto native = editor.automation.edit_selection(state(object(params, "expected"), editor.automation.state()),
                                                       kind, targets, primary);
  QJsonObject result{{"state", state(native.state)}, {"selection", ids(native.selection)},
      {"selection_count", static_cast<int>(native.selection.size())},
      {"selection_truncated", native.selection.size() > static_cast<std::size_t>(kReceiptIds)},
      {"primary", id_value(native.primary)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) {
    QJsonArray refused;
    for (const auto& item : native.refused) {
      if (refused.size() == kReceiptRefusals) break;
      refused.append(QJsonObject{{"target", text(item.target)}, {"code", text(item.code)}});
    }
    result["error"] = QJsonObject{{"code", text(native.refusal->code)}, {"message", text(native.refusal->message)}};
    result["refused"] = refused;
    result["refused_count"] = static_cast<int>(native.refused.size());
    return result;
  }
  result["status"] = "committed"; result["committed"] = true; result["changed"] = native.changed;
  // Selection is not authored intent, but the desktop records each changed selection as one
  // "Select Objects" step in the shared undo stack; Undo restores the previous selection.
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue("Select Objects") : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}
}  // namespace vecto_desktop::automation
