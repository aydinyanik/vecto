#include "automation_physics.hpp"
#include "automation_hierarchy.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_physics.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QJsonArray>
#include <array>

// API-027 (docs/slices/API-027-physics.md): physics describe, force/joint creation and the native physics edits.
namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
constexpr int kReceiptRefusals = 48;  // receipts stay within the 16 KiB retention reservation
constexpr std::array kKinds{"add_bodies", "add_soft_bodies", "remove_bodies", "body_values", "world", "force_values",
                            "force_targets", "joint_values", "reset", "unbake",
                            // API-041 (docs/slices/API-041-granular-liquid-rope.md)
                            "add_ropes", "remove_ropes", "rope_values", "rope_stroke_thickness", "rope_endpoint_pins",
                            "rope_pins", "rope_attach", "rope_detach", "rope_offset", "add_fluids", "remove_fluids"};

bool present(const QJsonObject& o, const QString& key) { return o.contains(key) && !o.value(key).isNull(); }
std::vector<std::string> ids(const QJsonObject& o, const QString& key, bool required) {
  if (!present(o, key)) {
    if (required) throw Error("invalid_request", "Expected an array of IDs");
    return {};
  }
  if (!o.value(key).isArray()) throw Error("invalid_request", "Expected an array of IDs");
  const auto items = o.value(key).toArray();
  if (items.size() > static_cast<qsizetype>(kPhysicsTargets)) throw Error("limit_exceeded", "Name at most 64 IDs");
  std::vector<std::string> result;
  for (const auto& item : items) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 128)
      throw Error("invalid_request", "Every ID must be a bounded nonempty string");
    result.push_back(item.toString().toStdString());
  }
  return result;
}
QJsonValue optional_text(const std::optional<std::string>& value) { return value ? QJsonValue(text(*value)) : QJsonValue(); }
QJsonValue plain(const AnimationValue& v) {
  if (const auto* n = std::get_if<double>(&v)) return *n;
  if (const auto* i = std::get_if<std::int64_t>(&v)) return static_cast<qint64>(*i);
  if (const auto* b = std::get_if<bool>(&v)) return *b;
  if (const auto* s = std::get_if<std::string>(&v)) return text(*s);
  return value(v);
}
QJsonObject numbers(const std::vector<std::pair<std::string, double>>& items) {
  QJsonObject result;
  for (const auto& [name, v] : items) result[text(name)] = v;
  return result;
}
QJsonObject with_refusal(QJsonObject result, const LifecycleRefusal& refusal, const std::vector<PropertyTargetRefusal>& targets) {
  result["error"] = QJsonObject{{"code", text(refusal.code)}, {"message", text(refusal.message)}};
  QJsonArray items;
  for (const auto& item : targets) {
    if (items.size() == kReceiptRefusals) break;
    QJsonObject entry{{"target", text(item.target)}, {"code", text(item.code)}};
    if (!item.property.empty()) entry["property"] = text(item.property);
    items.append(entry);
  }
  result["refused"] = items;
  result["refused_count"] = static_cast<int>(targets.size());
  return result;
}

QJsonObject world_json(const PhysicsWorldView& w) {
  return {{"artboard", text(w.artboard)}, {"active", w.active}, {"authored", w.authored}, {"gravity_x", w.gravity_x},
          {"gravity_y", w.gravity_y}, {"units_per_meter", w.units_per_meter}, {"start_frame", w.start_frame},
          {"tick_rate", static_cast<qint64>(w.tick_rate)}, {"substeps", static_cast<qint64>(w.substeps)},
          {"multithreading", w.multithreading},
          {"walls", QJsonObject{{"left", w.walls[0]}, {"top", w.walls[1]}, {"right", w.walls[2]}, {"bottom", w.walls[3]}}},
          {"origin", QJsonObject{{"x", w.origin.x}, {"y", w.origin.y}}}};
}
QJsonObject body_json(const PhysicsBodyView& b) {
  return {{"owner", text(b.owner)}, {"mode", text(b.mode)}, {"collision_shape", text(b.collision_shape)},
          {"enabled", b.enabled}, {"fixed_rotation", b.fixed_rotation}, {"allow_sleep", b.allow_sleep},
          {"bullet", b.bullet}, {"numbers", numbers(b.numbers)}, {"breakable", b.breakable},
          {"fracture_pattern", text(b.fracture_pattern)}, {"settings_link", optional_text(b.settings_link)},
          {"bake", b.baked ? QJsonValue(QJsonObject{{"first", b.bake_first}, {"last", b.bake_last}, {"stale", b.bake_stale}})
                           : QJsonValue()}};
}
QJsonObject force_json(const PhysicsForceView& f) {
  QJsonArray targets, exclusions;
  for (const auto& t : f.targets)
    targets.append(QJsonObject{{"owner", text(t.owner)}, {"application", text(t.application)}, {"multiplier", t.multiplier}});
  for (const auto& id : f.exclusions) exclusions.append(text(id));
  return {{"id", text(f.id)}, {"name", text(f.name)}, {"kind", text(f.kind)}, {"enabled", f.enabled},
          {"all_bodies", f.all_bodies}, {"local_direction", f.local_direction}, {"numbers", numbers(f.numbers)},
          {"targets", targets}, {"exclusions", exclusions}, {"fields", static_cast<int>(f.fields)}};
}
QJsonObject joint_json(const PhysicsJointView& j) {
  QJsonObject values;
  for (const auto& [name, v] : j.values) values[text(name)] = plain(v);
  return {{"id", text(j.id)}, {"name", text(j.name)}, {"kind", text(j.kind)}, {"enabled", j.enabled},
          {"a", optional_text(j.a)}, {"b", optional_text(j.b)}, {"cloner", optional_text(j.cloner)}, {"values", values}};
}

QJsonObject rope_json(const PhysicsRopeView& r) {
  QJsonArray pins, attachments;
  for (const auto& key : r.pins) pins.append(text(key));
  for (const auto& a : r.attachments)
    attachments.append(QJsonObject{{"id", text(a.id)}, {"source", text(a.source_tag)}, {"body", text(a.body)},
        {"location", a.location_tag ? optional_text(a.location_tag) : optional_text(a.location_null)},
        {"offset", QJsonObject{{"x", a.offset.x}, {"y", a.offset.y}}}, {"each_member", a.each_member},
        {"side", a.captured_side ? "captured" : "both"}, {"members", static_cast<qint64>(a.members)}});
  return {{"id", text(r.id)}, {"owner", text(r.owner)}, {"enabled", r.enabled}, {"self_collision", r.self_collision},
          {"numbers", numbers(r.numbers)}, {"pins", pins}, {"attachments", attachments},
          {"settings_link", optional_text(r.settings_link)}};
}
QJsonObject fluid_json(const PhysicsFluidView& f) {
  return {{"id", text(f.id)}, {"owner", text(f.owner)}, {"material", text(f.material)}, {"enabled", f.enabled},
          {"display", text(f.display)}, {"record_data", f.record_data}, {"source", optional_text(f.source)},
          {"numbers", numbers(f.numbers)}};
}

PhysicsEditRequest edit_request(const QJsonObject& params) {
  const auto token = string(params, "kind");
  const auto found = std::ranges::find_if(kKinds, [&](const char* k) { return token == k; });
  if (found == kKinds.end()) throw Error("invalid_request", "Unknown physics edit kind");
  PhysicsEditRequest request;
  request.kind = static_cast<PhysicsEditKind>(found - kKinds.begin());
  using Kind = PhysicsEditKind;
  const auto kind = request.kind;
  if (kind == Kind::force_targets) {
    request.force = string(params, "force").toStdString();
    request.targets = ids(params, "bodies", true);
  } else if (kind != Kind::world && kind != Kind::reset) {
    request.targets = ids(params, "targets", true);
  }
  if (kind == Kind::add_bodies && present(params, "static")) {
    if (!params.value("static").isBool()) throw Error("invalid_request", "static is a Boolean");
    request.flag = params.value("static").toBool();
  }
  if (kind == Kind::world && present(params, "artboard")) request.artboard = string(params, "artboard").toStdString();
  if (kind == Kind::add_fluids) request.material = string(params, "material").toStdString();
  if (kind == Kind::rope_pins) request.items = ids(params, "pins", true);
  if (kind == Kind::rope_detach) request.items = ids(params, "attachments", true);
  if (kind == Kind::rope_attach) {
    request.source = string(params, "source").toStdString();
    request.body = string(params, "body").toStdString();
    if (present(params, "location")) request.location = string(params, "location").toStdString();
    request.side = present(params, "side") ? string(params, "side").toStdString() : std::string("both");
    if (present(params, "each_member")) {
      if (!params.value("each_member").isBool()) throw Error("invalid_request", "each_member is a Boolean");
      request.flag = params.value("each_member").toBool();
    }
  }
  if (kind == Kind::rope_offset) {
    request.attachment = string(params, "attachment").toStdString();
    const auto offset = params.value("offset").toObject();
    if (!params.value("offset").isObject() || !offset.value("x").isDouble() || !offset.value("y").isDouble())
      throw Error("invalid_request", "offset is {x, y} in document units");
    request.offset = {offset.value("x").toDouble(), offset.value("y").toDouble()};
  }
  if (kind == Kind::body_values || kind == Kind::world || kind == Kind::force_values || kind == Kind::joint_values ||
      kind == Kind::rope_values) {
    if (!params.value("values").isObject()) throw Error("invalid_request", "values is an object of name: value");
    const auto values = params.value("values").toObject();
    if (values.size() > static_cast<qsizetype>(kPhysicsValues)) throw Error("limit_exceeded", "Name at most 32 values");
    for (auto it = values.begin(); it != values.end(); ++it) {
      if (it.key().toUtf8().size() > 128) throw Error("invalid_request", "Value names have at most 128 bytes");
      const auto v = it.value();
      PropertyValue value;
      if (v.isBool()) value = v.toBool();
      else if (v.isDouble()) value = v.toDouble();
      else if (v.isString() && v.toString().toUtf8().size() <= 128) value = v.toString().toStdString();
      else throw Error("invalid_request", "A value is a number, Boolean or short string");
      request.values.emplace_back(it.key().toStdString(), std::move(value));
    }
  }
  return request;
}
}  // namespace

QJsonObject describe_physics(EditorServices& editor, const QJsonObject& params) {
  const auto targets = ids(params, "targets", false), artboards = ids(params, "artboards", false);
  const auto native = editor.automation.describe_physics(targets, artboards);
  QJsonObject result{{"state", state(native.state)}, {"consistency", "authored_base_values"}};
  if (native.refusal) return with_refusal(result, *native.refusal, native.refused);
  QJsonArray worlds, bodies, forces, joints, ropes, fluids;
  for (const auto& w : native.worlds) worlds.append(world_json(w));
  for (const auto& b : native.bodies) bodies.append(body_json(b));
  for (const auto& f : native.forces) forces.append(force_json(f));
  for (const auto& j : native.joints) joints.append(joint_json(j));
  for (const auto& r : native.ropes) ropes.append(rope_json(r));
  for (const auto& f : native.fluids) fluids.append(fluid_json(f));
  result["worlds"] = worlds;
  result["bodies"] = bodies;
  result["forces"] = forces;
  result["joints"] = joints;
  result["ropes"] = ropes;
  result["fluids"] = fluids;
  result["truncated"] = native.truncated;
  return result;
}

bool physics_method(const QString& method) {
  return method == "physics_create" || method == "physics_edit" || method == "physics_bake";
}

QJsonObject physics_mutation(const QString& method, const QJsonObject& params, EditorServices& editor) {
  const auto expected = state(object(params, "expected"), editor.automation.state());
  if (method == "physics_create") {
    auto request = creation_context(params, 4);
    request.kind = string(params, "kind").toStdString();
    return hierarchy_receipt(editor.automation.create_physics_object(expected, request), editor);
  }
  const auto native = editor.automation.edit_physics(expected, edit_request(params));
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return with_refusal(result, *native.refusal, native.refused);
  result["status"] = "committed";
  result["committed"] = true;
  result["kind"] = params.value("kind").toString();
  result["message"] = text(native.message);
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}
}  // namespace vecto_desktop::automation
