#include "automation_constraints.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_constraints.hpp"
#include "vecto/core/editor_services.hpp"
#include <QtCore/QJsonArray>
#include <array>

// API-026 (docs/slices/API-026-rigs-constraints.md): Rig Binding/Bone describe, Point Selection tag describe and the
// request parsing of `rig_edit` and `point_tag_edit`.
namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
constexpr std::array kRigKinds{"add_ik", "ik_target", "switch_ik", "match", "bind", "rebind", "method", "reset_weights",
                               "bones", "influence", "mirror_weights"};
constexpr std::array kPointKinds{"create", "rename", "delete", "members"};
constexpr std::array kActions{"replace", "add", "subtract", "toggle", "clear", "invert"};
constexpr std::array kMethods{"curve_follow", "weighted", "mesh"};  // RigBindingMethod order

template <std::size_t N>
std::size_t token(const QJsonObject& o, const QString& key, const std::array<const char*, N>& tokens) {
  const auto value = string(o, key);
  for (std::size_t i = 0; i < N; ++i) if (value == tokens[i]) return i;
  throw Error("invalid_request", "Unknown enumeration token");
}
QJsonObject refusal(QJsonObject result, const LifecycleRefusal& refusal, const std::vector<PropertyTargetRefusal>& targets) {
  result["error"] = QJsonObject{{"code", text(refusal.code)}, {"message", text(refusal.message)}};
  QJsonArray items;
  for (const auto& item : targets) {
    if (items.size() == 48) break;
    items.append(QJsonObject{{"target", text(item.target)}, {"code", text(item.code)}});
  }
  result["refused"] = items;
  result["refused_count"] = static_cast<int>(targets.size());
  return result;
}
}  // namespace

RigEditRequest rig_request(const QJsonObject& params) {
  RigEditRequest request;
  request.kind = static_cast<RigEditKind>(token(params, "kind", kRigKinds));
  const auto flag = [&](const char* key, const char* yes, const char* no) {
    const auto value = string(params, key);
    if (value != yes && value != no) throw Error("invalid_request", "Unknown enumeration token");
    request.flag = value == yes;
  };
  switch (request.kind) {
    case RigEditKind::add_ik:
      request.root = string(params, "root").toStdString();
      request.end = string(params, "end").toStdString();
      break;
    case RigEditKind::ik_target:
      request.tag = string(params, "tag").toStdString();
      flag("role", "bend", "end");
      break;
    case RigEditKind::switch_ik: request.ids = rig_ids(params, "tags", kConstraintTargets); flag("mode", "ik", "fk"); break;
    case RigEditKind::match:
      request.ids = rig_ids(params, "tags", kConstraintTargets);
      flag("direction", "fk_to_ik", "ik_to_fk");
      break;
    case RigEditKind::bind:
      request.ids = rig_ids(params, "artwork", kConstraintTargets);
      request.bones = rig_ids(params, "bones", kConstraintTargets);
      if (params.contains("method") && !params.value("method").isNull())
        request.method = static_cast<RigBindingMethod>(token(params, "method", kMethods));
      request.flag = params.value("hierarchy").toBool(false);
      break;
    case RigEditKind::rebind: case RigEditKind::reset_weights:
      request.ids = rig_ids(params, "bindings", kConstraintTargets);
      break;
    case RigEditKind::mirror_weights:
      request.ids = rig_ids(params, "bindings", kConstraintTargets);
      flag("direction", "left_to_right", "right_to_left");
      break;
    case RigEditKind::method:
      request.ids = rig_ids(params, "bindings", kConstraintTargets);
      request.method = static_cast<RigBindingMethod>(token(params, "method", kMethods));
      break;
    case RigEditKind::bones:
      request.binding = string(params, "binding").toStdString();
      request.bones = rig_ids(params, "bones", kConstraintTargets);
      break;
    case RigEditKind::influence: {
      if (!params.value("pairs").isArray()) throw Error("invalid_request", "pairs must be an array");
      const auto pairs = params.value("pairs").toArray();
      if (pairs.size() > static_cast<qsizetype>(kConstraintTargets)) throw Error("limit_exceeded", "Too many pairs");
      for (const auto& item : pairs) {
        if (!item.isObject()) throw Error("invalid_request", "Each pair is {binding, bone}");
        request.pairs.emplace_back(string(item.toObject(), "binding").toStdString(),
                                   string(item.toObject(), "bone").toStdString());
      }
      request.value = number(params, "value");
      break;
    }
  }
  return request;
}

PointTagEditRequest point_tag_request(const QJsonObject& params) {
  PointTagEditRequest request;
  request.kind = static_cast<PointTagEditKind>(token(params, "kind", kPointKinds));
  request.curve = string(params, "curve").toStdString();
  if (request.kind != PointTagEditKind::create) request.tag = string(params, "tag").toStdString();
  if (request.kind == PointTagEditKind::create || request.kind == PointTagEditKind::rename)
    request.name = params.contains("name") ? string(params, "name", 256).toStdString() : std::string("Point Selection");
  if (request.kind == PointTagEditKind::create || request.kind == PointTagEditKind::members)
    request.anchors = rig_ids(params, "anchors", kPointTagAnchors);
  if (request.kind == PointTagEditKind::members)
    request.action = static_cast<PointMembershipAction>(token(params, "action", kActions));
  return request;
}

QJsonObject describe_rigs(EditorServices& editor, const QJsonObject& params) {
  const auto native = editor.automation.describe_rigs(rig_ids(params, "targets", kConstraintTargets));
  QJsonObject result{{"state", state(native.state)}, {"consistency", "authored_base_values"}};
  if (native.refusal) return refusal(result, *native.refusal, native.refused);
  QJsonArray bindings, bones;
  for (const auto& b : native.bindings) {
    QJsonArray route;
    for (const auto& [bone, influence] : b.bones) route.append(QJsonObject{{"bone", text(bone)}, {"influence", influence}});
    bindings.append(QJsonObject{{"id", text(b.id)}, {"artwork", text(b.artwork)}, {"method", text(b.method)},
                                {"influence", b.influence}, {"bones", route}});
  }
  for (const auto& b : native.bones) {
    QJsonArray chains;
    for (const auto& chain : b.chains) chains.append(text(chain));
    bones.append(QJsonObject{{"id", text(b.id)}, {"bone", QJsonObject{{"length", b.length}, {"stretch", b.stretch}}},
                             {"chains", chains}});
  }
  result["bindings"] = bindings;
  result["bones"] = bones;
  return result;
}

QJsonObject describe_point_tags(EditorServices& editor, const QJsonObject& params) {
  const auto native = editor.automation.describe_point_tags(rig_ids(params, "curves", kConstraintTargets));
  QJsonObject result{{"state", state(native.state)}};
  if (native.refusal) return refusal(result, *native.refusal, native.refused);
  QJsonArray curves;
  for (const auto& curve : native.curves) {
    QJsonArray tags;
    for (const auto& tag : curve.tags) {
      QJsonArray members;
      for (const auto& member : tag.members) members.append(text(member.text()));
      tags.append(QJsonObject{{"id", text(tag.id.text())}, {"name", text(tag.name)}, {"members", members}});
    }
    curves.append(QJsonObject{{"curve", text(curve.curve)}, {"tags", tags}});
  }
  result["curves"] = curves;
  return result;
}
}  // namespace vecto_desktop::automation
