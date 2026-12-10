#include "automation_paths.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_paths.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QJsonArray>
#include <array>
#include <cmath>
#include <utility>

namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
// Receipts stay within the 16 KiB per-record retention reservation.
constexpr int kReceiptIds = 64, kReceiptComponents = 32, kReceiptRefusals = 48;
// In PathEditKind order.
constexpr std::array kKinds{"move", "node", "insert", "contour", "select", "key", "convert", "merge", "split", "restore",
                            "shape_builder", "to_spline_3d", "flatten", "move_3d"};
constexpr std::array kActions{"sharp", "smooth", "break_handles", "link_handles", "equal_handles", "open_at",
                              "reverse_subpath", "add_after", "delete", "straighten_following_segment",
                              "unround_corner", "restore_live_corner"};
constexpr std::array kComponents{"anchor", "in", "out"};
constexpr std::array kPointTypes{"sharp", "corner", "smooth", "symmetric"};
constexpr std::array kModes{"intersect", "create", "erase"};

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
QJsonArray array(const QJsonObject& o, const QString& key, std::size_t limit, bool required = true) {
  if (!present(o, key) && !required) return {};
  if (!o.value(key).isArray()) throw Error("invalid_request", "Expected an array");
  const auto items = o.value(key).toArray();
  if (items.size() > static_cast<qsizetype>(limit)) throw Error("limit_exceeded", "Too many entries");
  return items;
}
std::vector<std::string> strings(const QJsonObject& o, const QString& key, std::size_t limit) {
  std::vector<std::string> result;
  for (const auto& item : array(o, key, limit)) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 128)
      throw Error("invalid_request", "Every entry must be a bounded nonempty string");
    result.push_back(item.toString().toStdString());
  }
  return result;
}
QJsonObject entry(const QJsonValue& value) {
  if (!value.isObject()) throw Error("invalid_request", "Expected an array of objects");
  return value.toObject();
}
Point point_of(const QJsonObject& o) { return {number(o, "x"), number(o, "y")}; }
SpatialPoint point_3d_of(const QJsonObject& o) { return {number(o, "x"), number(o, "y"), number(o, "z")}; }
PathSpace space_of(const QJsonObject& o) {
  if (!present(o, "space") || string(o, "space") == "local") return PathSpace::local;
  if (string(o, "space") == "world") return PathSpace::world;
  throw Error("invalid_request", "space is local or world");
}
QJsonValue point(const std::optional<Point>& value) {
  return value ? QJsonValue(QJsonObject{{"x", value->x}, {"y", value->y}}) : QJsonValue();
}
QJsonValue local_z(const std::optional<double>& value) { return value ? QJsonValue(*value) : QJsonValue(); }
QJsonArray ids(const std::vector<Uuid>& values) {
  QJsonArray result;
  for (const auto& id : values)
    if (result.size() < kReceiptIds) result.append(text(id.text()));
  return result;
}
QJsonObject component(const PathComponentRef& ref) {
  return {{"owner", text(ref.owner.text())}, {"contour", text(ref.contour.text())}, {"anchor", text(ref.anchor.text())},
          {"component", kComponents[static_cast<std::size_t>(ref.component)]}};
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
QJsonObject describe_one(const Document& document, const PathDescription& target) {
  QJsonObject entry{{"id", text(target.id.text())},
                    {"name", document.contains_node(target.id) ? QJsonValue(text(document.name_of(target.id))) : QJsonValue()},
                    {"curve", target.curve}, {"spline_3d", target.spline_3d}};
  if (!target.curve) return entry;
  const auto& m = target.world_matrix;
  entry["even_odd"] = target.even_odd;
  entry["world_matrix"] = QJsonArray{m.a, m.b, m.c, m.d, m.tx, m.ty};
  entry["anchor_count"] = static_cast<int>(target.anchor_count);
  entry["truncated"] = target.truncated;
  QJsonArray contours;
  for (const auto& contour : target.contours) {
    QJsonArray segments, anchors;
    for (const auto& segment : contour.segments) segments.append(text(segment.text()));
    for (const auto& item : contour.anchors) {
      const auto& anchor = item.anchor;
      QJsonObject described{{"id", text(anchor.id.text())}, {"position", point(anchor.position)},
          {"in", point(item.in)}, {"out", point(item.out)},
          {"type", kPointTypes[static_cast<std::size_t>(anchor.type)]},
          {"corner_radius", anchor.corner_radius ? QJsonValue(*anchor.corner_radius) : QJsonValue()},
          {"point_id", anchor.point_id ? QJsonValue(static_cast<double>(*anchor.point_id)) : QJsonValue()},
          {"bound", anchor.binding.has_value()}, {"keyed", item.keyed}};
      if (target.spline_3d) {
        // Local Z of the anchor and of its handle ends (null without a handle), beside position/in/out.
        described["z"] = local_z(item.z);
        described["in_z"] = local_z(item.in_z);
        described["out_z"] = local_z(item.out_z);
      }
      anchors.append(described);
    }
    contours.append(QJsonObject{{"id", text(contour.id.text())}, {"closed", contour.closed}, {"segments", segments},
                                {"anchors", anchors}});
  }
  entry["contours"] = contours;
  QJsonArray selected;
  for (const auto& ref : target.selected) selected.append(component(ref));
  entry["selected"] = selected;
  return entry;
}
std::vector<PathAnchorSpec> anchor_specs(const QJsonObject& params, bool required) {
  std::vector<PathAnchorSpec> result;
  for (const auto& item : array(params, "anchors", kPathAnchors, required)) {
    const auto value = entry(item);
    result.push_back({string(value, "contour").toStdString(), string(value, "anchor").toStdString()});
  }
  return result;
}
}  // namespace

QJsonObject describe_paths(EditorServices& editor, const QJsonObject& params) {
  const auto space = space_of(params);
  const auto native = editor.automation.describe_paths(strings(params, "targets", kPathTargets), space);
  QJsonObject result{{"state", state(native.state)}, {"space", space == PathSpace::world ? "world" : "local"},
                     {"consistency", "displayed_pose_of_latest_published_frame"}};
  if (native.refusal) return refused(result, native);
  QJsonArray described;
  for (const auto& target : native.targets) described.append(describe_one(editor.session.document(), target));
  result["targets"] = described;
  return result;
}

QJsonObject path_regions(EditorServices& editor, const QJsonObject& params) {
  // The latest published frame, as the canvas tool prepares its plan.
  const auto native = editor.automation.shape_builder_regions(strings(params, "sources", kMaxShapeBuilderOperands),
                                                              editor.frame.scene());
  QJsonObject result{{"state", state(native.state)}};
  if (native.refusal) return refused(result, native);
  QJsonArray regions;
  for (const auto& region : native.regions)
    regions.append(QJsonObject{{"key", static_cast<double>(region.key)}, {"bounds", QJsonObject{{"x", region.bounds.x},
        {"y", region.bounds.y}, {"width", region.bounds.width}, {"height", region.bounds.height}}}});
  result["revision"] = QString::number(native.revision);
  result["primary"] = text(native.primary.text());
  result["sources"] = ids(native.sources);
  result["regions"] = regions;
  return result;
}

bool path_method(const QString& method) { return method == "path_edit"; }

QJsonObject path_mutation(const QJsonObject& params, EditorServices& editor) {
  PathEditRequest request;
  const auto kind = string(params, "kind");
  request.kind = static_cast<PathEditKind>(token(params, "kind", kKinds, 0));
  switch (request.kind) {
    case PathEditKind::move:
      request.owner = string(params, "owner").toStdString();
      request.space = space_of(params);
      request.break_handles = boolean(params, "break_handles", false);
      for (const auto& item : array(params, "moves", kPathAnchors)) {
        const auto value = entry(item);
        request.moves.push_back({string(value, "contour").toStdString(), string(value, "anchor").toStdString(),
            static_cast<PathComponent>(token(value, "component", kComponents, 0)), point_of(object(value, "position"))});
      }
      break;
    case PathEditKind::node:
      request.owner = string(params, "owner").toStdString();
      request.anchors = anchor_specs(params, true);
      if (!present(params, "action")) throw Error("invalid_request", "Name the node action");
      request.action = static_cast<PathNodeAction>(token(params, "action", kActions, 0));
      break;
    case PathEditKind::insert:
      request.owner = string(params, "owner").toStdString();
      request.contour = string(params, "contour").toStdString();
      request.segment = string(params, "segment").toStdString();
      request.parameter = number(params, "parameter");
      break;
    case PathEditKind::contour:
      request.owner = string(params, "owner").toStdString();
      request.contour = string(params, "contour").toStdString();
      if (!params.value("closed").isBool()) throw Error("invalid_request", "closed is a boolean");
      request.closed = params.value("closed").toBool();
      break;
    case PathEditKind::select:
      request.owner = string(params, "owner").toStdString();
      request.anchors = anchor_specs(params, true);
      break;
    case PathEditKind::key: {
      request.owner = string(params, "owner").toStdString();
      request.anchors = anchor_specs(params, true);
      constexpr std::array commands{"set", "clear_key", "clear_track"};
      constexpr std::array native{ComponentKeyCommand::set, ComponentKeyCommand::clear_key, ComponentKeyCommand::clear_track};
      request.key = native[token(params, "command", commands, 0)];
      constexpr std::array channels{"point", "corner"};
      request.corner_channels = token(params, "channels", channels, 0) == 1;
      break;
    }
    case PathEditKind::restore:
      request.targets = {string(params, "target").toStdString()};
      break;
    case PathEditKind::shape_builder:
      request.targets = strings(params, "sources", kMaxShapeBuilderOperands);
      request.mode = static_cast<ShapeBuilderMode>(token(params, "mode", kModes, 1));
      for (const auto& item : array(params, "regions", kMaxShapeBuilderGestureRegions, false)) {
        if (!item.isDouble() || item.toDouble() < 0 || std::floor(item.toDouble()) != item.toDouble())
          throw Error("invalid_request", "Region keys are nonnegative integers");
        request.regions.push_back(static_cast<std::size_t>(item.toDouble()));
      }
      for (const auto& item : array(params, "points", kMaxShapeBuilderGestureRegions, false))
        request.points.push_back(point_of(entry(item)));
      if (present(params, "revision")) {
        bool ok{};
        request.revision = string(params, "revision", 20).toULongLong(&ok);
        if (!ok) throw Error("invalid_request", "revision is the regions call's decimal string");
      }
      break;
    case PathEditKind::move_3d:
      request.owner = string(params, "owner").toStdString();
      for (const auto& item : array(params, "moves", kPathAnchors)) {
        const auto value = entry(item);
        PathMove3DSpec move;
        move.contour = string(value, "contour").toStdString();
        move.anchor = string(value, "anchor").toStdString();
        move.component = static_cast<PathComponent>(token(value, "component", kComponents, 0));
        move.position = point_3d_of(object(value, "position"));
        request.moves_3d.push_back(std::move(move));
      }
      break;
    case PathEditKind::flatten:
      request.targets = strings(params, "targets", kPathTargets);
      request.discard_depth = boolean(params, "discard_depth", false);
      break;
    default:  // convert, merge, split, to_spline_3d
      request.targets = strings(params, "targets", kPathTargets);
      request.glyphs = boolean(params, "glyphs", false);
      break;
  }
  const auto native = editor.automation.edit_paths(state(object(params, "expected"), editor.automation.state()), request);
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
    if (components.size() < kReceiptComponents) components.append(component(ref));
  result["components"] = components;
  result["components_count"] = static_cast<int>(native.components.size());
  result["message"] = text(native.message);
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}
}  // namespace vecto_desktop::automation
