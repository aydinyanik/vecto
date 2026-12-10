#include "automation_bones.hpp"
#include "automation_hierarchy.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_bones.hpp"
#include "vecto/core/editor_services.hpp"
#include <QtCore/QJsonArray>
#include <array>
#include <cmath>

// API-042 (docs/slices/API-042-bones-setup-poses.md): Bone and Poses tag describes, and the request parsing of
// `bone_edit` and `pose_edit`.
namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
constexpr std::array kBoneKinds{"draw", "extrude", "move_joint", "set", "divide", "dissolve", "reverse", "mirror",
                                "mirror_rig", "make_symmetric", "break_symmetry", "capture_rest", "reset_pose",
                                "preset", "behavior"};  // BoneEditKind order
constexpr std::array kPoseKinds{"capture", "update", "apply", "reset_neutral", "set_neutral", "duplicate", "mirror",
                                "add_slider", "rename", "remove", "move"};  // PoseEditKind order
constexpr std::array kPresets{"smooth_limb", "structured_limb", "tail", "hair_strand", "biped", "quadruped", "creature",
                              "face"};  // RigPreset order
constexpr std::array kBehaviors{"stretch", "soft"};
constexpr std::array kAxes{"vertical", "horizontal"};
constexpr std::array kCenters{"root", "artboard"};
constexpr std::array kNaming{"suffix_space", "suffix_dot", "suffix_underscore", "prefix_space", "none"};
constexpr std::array kSpaces{"world", "artboard"};
constexpr int kReceiptRefusals = 48;

bool present(const QJsonObject& o, const QString& key) { return o.contains(key) && !o.value(key).isNull(); }
template <std::size_t N>
std::size_t token(const QJsonObject& o, const QString& key, const std::array<const char*, N>& tokens, std::size_t fallback) {
  if (!present(o, key)) return fallback;
  const auto value = string(o, key);
  for (std::size_t i = 0; i < N; ++i) if (value == tokens[i]) return i;
  throw Error("invalid_request", "Unknown enumeration token");
}
template <std::size_t N>
std::size_t required_token(const QJsonObject& o, const QString& key, const std::array<const char*, N>& tokens) {
  if (!present(o, key)) throw Error("invalid_request", "A required enumeration token is missing");
  return token(o, key, tokens, 0);
}
bool boolean(const QJsonObject& o, const QString& key) {
  if (!present(o, key)) return false;
  if (!o.value(key).isBool()) throw Error("invalid_request", "Expected a Boolean");
  return o.value(key).toBool();
}
std::vector<std::string> ids(const QJsonObject& o, const QString& key, std::size_t limit) {
  if (!present(o, key)) return {};
  if (!o.value(key).isArray()) throw Error("invalid_request", "Expected an array of IDs");
  const auto items = o.value(key).toArray();
  if (items.size() > static_cast<qsizetype>(limit)) throw Error("limit_exceeded", "Too many IDs");
  std::vector<std::string> result;
  for (const auto& item : items) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 128)
      throw Error("invalid_request", "Every ID must be a bounded nonempty string");
    result.push_back(item.toString().toStdString());
  }
  return result;
}
Point point_of(const QJsonValue& value) {
  if (!value.isObject()) throw Error("invalid_request", "A point is {x, y}");
  const auto o = value.toObject();
  return {number(o, "x"), number(o, "y")};
}
QJsonObject point(Point p) { return {{"x", p.x}, {"y", p.y}}; }
QJsonValue plain(const AnimationValue& v) {
  if (const auto* n = std::get_if<double>(&v)) return *n;
  if (const auto* i = std::get_if<std::int64_t>(&v)) return static_cast<qint64>(*i);
  if (const auto* b = std::get_if<bool>(&v)) return *b;
  if (const auto* s = std::get_if<std::string>(&v)) return text(*s);
  return value(v);
}
QJsonObject with_refusal(QJsonObject result, const LifecycleRefusal& refusal, const std::vector<PropertyTargetRefusal>& targets) {
  result["error"] = QJsonObject{{"code", text(refusal.code)}, {"message", text(refusal.message)}};
  QJsonArray items;
  for (const auto& item : targets) {
    if (items.size() == kReceiptRefusals) break;
    items.append(QJsonObject{{"target", text(item.target)}, {"code", text(item.code)}});
  }
  result["refused"] = items;
  result["refused_count"] = static_cast<int>(targets.size());
  return result;
}
QJsonObject settings_json(const RigMirrorSettings& s) {
  return {{"axis", kAxes[static_cast<std::size_t>(s.axis)]}, {"center", kCenters[static_cast<std::size_t>(s.center)]},
          {"naming", kNaming[static_cast<std::size_t>(s.naming)]}};
}
}  // namespace

BoneSessionFlags bone_session_flags(const QJsonObject& params, EditorServices& editor) {
  BoneSessionFlags flags;
  flags.setup = boolean(params, "setup");
  flags.mirror_bones = boolean(params, "mirror_bones");
  flags.mirror_posing = boolean(params, "mirror_posing");
  if (present(params, "mirror_settings")) {
    const auto o = object(params, "mirror_settings");
    auto settings = editor.drawing_layers.rig_mirror_settings();
    using S = RigMirrorSettings;
    settings.axis = static_cast<S::Axis>(token(o, "axis", kAxes, static_cast<std::size_t>(settings.axis)));
    settings.center = static_cast<S::Center>(token(o, "center", kCenters, static_cast<std::size_t>(settings.center)));
    settings.naming = static_cast<S::Naming>(token(o, "naming", kNaming, static_cast<std::size_t>(settings.naming)));
    flags.mirror_settings = settings;
  }
  return flags;
}

BoneEditRequest bone_request(const QJsonObject& params, EditorServices& editor) {
  BoneEditRequest request;
  using Kind = BoneEditKind;
  request.kind = static_cast<Kind>(required_token(params, "kind", kBoneKinds));
  request.flags = bone_session_flags(params, editor);
  request.space = static_cast<BoneSpace>(token(params, "space", kSpaces, 0));
  const auto tips = [&] {
    if (!params.value("tips").isArray()) throw Error("invalid_request", "tips is an array of {x, y}");
    const auto items = params.value("tips").toArray();
    if (items.size() > static_cast<qsizetype>(kBoneTips)) throw Error("limit_exceeded", "At most 64 tips");
    for (const auto& item : items) request.tips.push_back(point_of(item));
  };
  switch (request.kind) {
    case Kind::draw:
      request.context = creation_context(params, static_cast<int>(CreationMode::selection_aware));
      if (present(params, "base")) request.base = point_of(params.value("base"));
      if (present(params, "tips")) tips();
      break;
    case Kind::preset:
      request.context = creation_context(params, static_cast<int>(CreationMode::selection_aware));
      request.preset = static_cast<RigPreset>(required_token(params, "preset", kPresets));
      break;
    case Kind::extrude:
      request.bone = string(params, "bone").toStdString();
      request.flag = boolean(params, "at_base");
      tips();
      break;
    case Kind::move_joint: {
      request.bone = string(params, "bone").toStdString();
      const auto joint = string(params, "joint");
      if (joint != "base" && joint != "tip") throw Error("invalid_request", "joint is base or tip");
      request.flag = joint == "tip";
      request.point = point_of(params.value("point"));
      break;
    }
    case Kind::set: {
      if (!params.value("values").isArray()) throw Error("invalid_request", "values is an array of {bone, property, value}");
      const auto items = params.value("values").toArray();
      if (items.size() > static_cast<qsizetype>(kBoneValueEdits)) throw Error("limit_exceeded", "At most 64 values");
      for (const auto& item : items) {
        if (!item.isObject()) throw Error("invalid_request", "values is an array of {bone, property, value}");
        const auto o = item.toObject();
        const auto v = o.value("value");
        if (!v.isDouble() && !v.isBool()) throw Error("invalid_request", "Bone values are numbers or Booleans");
        request.values.push_back({string(o, "bone").toStdString(), string(o, "property").toStdString(),
                                  v.isBool() ? PropertyValue{v.toBool()} : PropertyValue{v.toDouble()}});
      }
      break;
    }
    case Kind::mirror:
      request.ids = ids(params, "bones", kBoneTargets);
      request.flag = boolean(params, "hierarchy");
      break;
    case Kind::divide: case Kind::dissolve: case Kind::reverse: case Kind::capture_rest: case Kind::reset_pose:
      request.ids = ids(params, "bones", kBoneTargets);
      break;
    case Kind::mirror_rig:
      request.ids = ids(params, "targets", kBoneTargets);
      request.flag = boolean(params, "in_place");
      break;
    case Kind::make_symmetric: case Kind::break_symmetry: request.ids = ids(params, "targets", kBoneTargets); break;
    case Kind::behavior:
      request.ids = ids(params, "targets", kBoneTargets);
      request.behavior = static_cast<RigBehavior>(required_token(params, "behavior", kBehaviors));
      break;
  }
  return request;
}

PoseEditRequest pose_request(const QJsonObject& params, EditorServices& editor) {
  PoseEditRequest request;
  using Kind = PoseEditKind;
  request.kind = static_cast<Kind>(required_token(params, "kind", kPoseKinds));
  request.flags = bone_session_flags(params, editor);
  request.tag = string(params, "tag").toStdString();
  if (request.kind != Kind::capture && request.kind != Kind::reset_neutral && request.kind != Kind::set_neutral)
    request.pose = string(params, "pose").toStdString();
  if (present(params, "name")) request.name = string(params, "name", 256).toStdString();
  if (request.kind == Kind::apply && present(params, "amount")) request.amount = number(params, "amount");
  if (request.kind == Kind::move) {
    const auto index = number(params, "index");
    if (!(index >= 0 && index <= 1e6) || std::floor(index) != index) throw Error("invalid_request", "index is a non-negative integer");
    request.index = static_cast<std::size_t>(index);
  }
  return request;
}

QJsonObject describe_bones(EditorServices& editor, const QJsonObject& params) {
  const auto targets = ids(params, "targets", kBoneTargets);
  const bool artboard = token(params, "space", kSpaces, 0) == 1;
  const auto native = editor.automation.describe_bones(targets, artboard);
  QJsonObject result{{"state", state(native.state)}, {"space", kSpaces[artboard ? 1 : 0]},
      {"session", QJsonObject{{"setup_mode", native.session.setup}, {"mirror_bones", native.session.mirror_bones},
                              {"mirror_posing", native.session.mirror_posing},
                              {"mirror_settings", settings_json(*native.session.mirror_settings)}}}};
  if (native.refusal) return with_refusal(result, *native.refusal, native.refused);
  QJsonArray bones;
  for (const auto& b : native.bones) {
    QJsonArray chains;
    for (const auto& chain : b.chains) chains.append(text(chain));
    bones.append(QJsonObject{{"id", text(b.id)}, {"name", text(b.name)},
        {"parent", b.parent.empty() ? QJsonValue() : QJsonValue(text(b.parent))}, {"parent_bone", b.parent_bone},
        {"joined", b.joined}, {"artboard", text(b.artboard)}, {"length", b.length}, {"stretch", b.stretch},
        {"local", QJsonObject{{"x", b.position.x}, {"y", b.position.y}, {"rotation", b.rotation}}},
        {"rest", QJsonObject{{"x", b.rest_position.x}, {"y", b.rest_position.y}, {"rotation", b.rest_rotation}}},
        {"base", point(b.base)}, {"tip", point(b.tip)}, {"shown_base", point(b.shown_base)}, {"shown_tip", point(b.shown_tip)},
        {"partner", b.partner.empty() ? QJsonValue() : QJsonValue(text(b.partner))}, {"chains", chains}});
  }
  result["bones"] = bones;
  result["truncated"] = native.truncated;
  return result;
}

QJsonObject describe_poses(EditorServices& editor, const QJsonObject& params) {
  const auto targets = ids(params, "targets", kBoneTargets);
  const auto native = editor.automation.describe_poses(targets);
  QJsonObject result{{"state", state(native.state)}, {"consistency", "authored_base_values"}};
  if (native.refusal) return with_refusal(result, *native.refusal, native.refused);
  QJsonArray tags;
  for (const auto& tag : native.tags) {
    QJsonArray poses;
    for (const auto& pose : tag.poses) {
      QJsonArray values;
      for (const auto& v : pose.values)
        values.append(QJsonObject{{"owner", text(v.owner.text())}, {"property", text(v.property)}, {"value", plain(v.value)}});
      poses.append(QJsonObject{{"id", text(pose.id)}, {"name", text(pose.name)}, {"weight", pose.weight},
                               {"value_count", static_cast<qint64>(pose.value_count)}, {"values", values}});
    }
    tags.append(QJsonObject{{"id", text(tag.id)}, {"owner", text(tag.owner)}, {"name", text(tag.name)},
                            {"neutral_count", static_cast<qint64>(tag.neutral_count)}, {"poses", poses}});
  }
  result["tags"] = tags;
  return result;
}
}  // namespace vecto_desktop::automation
