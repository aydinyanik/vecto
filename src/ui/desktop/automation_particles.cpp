#include "automation_particles.hpp"
#include "automation_hierarchy.hpp"
#include "automation_properties.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_particles.hpp"
#include "vecto/core/color.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QJsonArray>
#include <cmath>

// API-029 (docs/slices/API-029-particles.md): 3D particle describe, particle-object creation and the look gradient.
namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
constexpr int kReceiptRefusals = 48;  // receipts stay within the 16 KiB retention reservation

bool present(const QJsonObject& o, const QString& key) { return o.contains(key) && !o.value(key).isNull(); }
std::vector<std::string> ids(const QJsonObject& o, const QString& key, bool required) {
  if (!present(o, key)) {
    if (required) throw Error("invalid_request", "Expected an array of IDs");
    return {};
  }
  if (!o.value(key).isArray()) throw Error("invalid_request", "Expected an array of IDs");
  const auto items = o.value(key).toArray();
  if (items.size() > static_cast<qsizetype>(kParticleTargets)) throw Error("limit_exceeded", "Name at most 64 IDs");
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
QJsonArray texts(const std::vector<std::string>& values) {
  QJsonArray result;
  for (const auto& item : values) result.append(text(item));
  return result;
}
QJsonObject point(Point value) { return {{"x", value.x}, {"y", value.y}}; }
// An explicit colour object, as API-014 takes it: an RGB encoding with `rgba`, `cie-lab-d50` with `lab` + `alpha`, or
// `cmyk` with `cmyk` + `alpha`, parsed through the persisted encoding vocabulary.
Color parse_color(const QJsonValue& input) {
  if (!input.isObject()) throw Error("invalid_request", "A color is {type: color, encoding, components}");
  const auto o = input.toObject();
  if (string(o, "type") != "color") throw Error("invalid_request", "A color is {type: color, encoding, components}");
  const auto encoding = string(o, "encoding", 32);
  if (encoding == "ink") throw Error("unsupported_value", "Named ink colors belong to the swatch libraries");
  const bool cmyk = encoding == "cmyk", lab = encoding == "cie-lab-d50";
  const auto values = o.value(cmyk ? "cmyk" : lab ? "lab" : "rgba").toArray();
  if (values.size() != (lab ? 3 : 4)) throw Error("invalid_request", "Color components have the encoding's count");
  QString serialized = encoding;
  for (const auto& c : values) {
    if (!c.isDouble() || !std::isfinite(c.toDouble())) throw Error("invalid_request", "Color components must be finite");
    serialized += ' ' + QString::number(c.toDouble(), 'g', 17);
  }
  if (cmyk || lab) serialized += ' ' + QString::number(present(o, "alpha") ? number(o, "alpha") : 1.0, 'g', 17);
  const auto utf8 = serialized.toUtf8();
  const auto color = parse_color_serialized({utf8.constData(), static_cast<std::size_t>(utf8.size())});
  if (!color) throw Error("unsupported_value", "Unknown color encoding or components outside its range");
  return *color;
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

QJsonObject object_json(const ParticleObjectView& o) {
  QJsonObject values;
  for (const auto& [name, v] : o.values) values[text(name)] = plain(v);
  QJsonArray profiles, gradient, forces;
  for (const auto& profile : o.profiles) {
    QJsonArray points;
    for (const auto& p : profile.points)
      points.append(QJsonObject{{"id", text(p.id.text())}, {"position", p.position}, {"value", p.value},
          {"in_handle", point(p.in_handle)}, {"out_handle", point(p.out_handle)}, {"linked", p.tangents_linked}});
    profiles.append(QJsonObject{{"name", text(profile.name)}, {"points", points}});
  }
  for (const auto& stop : o.gradient) {
    QJsonObject described{{"id", text(stop.id.text())}, {"offset", stop.offset}, {"color", value(stop.color)}};
    write_gradient_stop_shape(described, stop);
    gradient.append(described);
  }
  for (const auto& force : o.forces)
    forces.append(QJsonObject{{"force", text(force.force)}, {"kind", text(force.kind)}, {"multiplier", force.multiplier}});
  return {{"id", text(o.id)}, {"name", text(o.name)}, {"role", text(o.role)}, {"system", text(o.system)},
          {"parent", optional_text(o.parent)}, {"depth", static_cast<qint64>(o.depth)}, {"enabled", o.enabled},
          {"values", values}, {"event_source", optional_text(o.event_source)},
          {"emitter_source", optional_text(o.emitter_source)},
          {"material", optional_text(o.material)}, {"material_tag", optional_text(o.material_tag)},
          {"change_target", optional_text(o.change_target)},
          {"condition_test", o.condition_test.empty() ? QJsonValue() : QJsonValue(text(o.condition_test))},
          {"conditions", texts(o.conditions)}, {"sources", texts(o.sources)},
          {"avoid_objects", texts(o.avoid_objects)}, {"surface_objects", texts(o.surface_objects)},
          {"form_objects", texts(o.form_objects)}, {"profiles", profiles},
          {"gradient", gradient}, {"forces", forces}};
}

ParticleGradientRequest gradient_request(const QJsonObject& params) {
  ParticleGradientRequest request;
  request.targets = ids(params, "targets", true);
  for (const auto* flag : {"trail", "replace_values"})
    if (present(params, flag) && !params.value(flag).isBool()) throw Error("invalid_request", "trail and replace_values are Booleans");
  request.trail = params.value("trail").toBool();
  request.replace_values = params.value("replace_values").toBool();
  if (!params.value("stops").isArray()) throw Error("invalid_request", "stops is an array of {id?, offset, color}");
  const auto stops = params.value("stops").toArray();
  if (stops.size() > static_cast<qsizetype>(kParticleGradientStops)) throw Error("limit_exceeded", "At most 256 stops");
  for (const auto& item : stops) {
    if (!item.isObject()) throw Error("invalid_request", "stops is an array of {id?, offset, color}");
    const auto stop = item.toObject();
    ParticleGradientStop value;
    if (present(stop, "id")) value.id = string(stop, "id").toStdString();
    value.offset = number(stop, "offset");
    value.color = parse_color(stop.value("color"));
    GradientStop shape;
    read_gradient_stop_shape(stop, shape);
    value.interpolation = shape.interpolation;
    value.midpoint = shape.midpoint;
    request.stops.push_back(std::move(value));
  }
  return request;
}
}  // namespace

QJsonObject describe_particles(EditorServices& editor, const QJsonObject& params) {
  const auto targets = ids(params, "targets", false), artboards = ids(params, "artboards", false);
  const auto native = editor.automation.describe_particles(targets, artboards);
  QJsonObject result{{"state", state(native.state)}, {"consistency", "authored_base_values"}};
  if (native.refusal) return with_refusal(result, *native.refusal, native.refused);
  QJsonArray objects, kinds;
  for (const auto& o : native.objects) objects.append(object_json(o));
  for (const auto& kind : automation_particle_kinds()) kinds.append(text(kind));
  result["objects"] = objects;
  result["truncated"] = native.truncated;
  result["kinds"] = kinds;
  return result;
}

bool particle_method(const QString& method) { return method == "particle_create" || method == "particle_edit"; }

QJsonObject particle_mutation(const QString& method, const QJsonObject& params, EditorServices& editor) {
  const auto expected = state(object(params, "expected"), editor.automation.state());
  if (method == "particle_create") {
#if defined(__linux__) || defined(VECTO_HAS_PARTICLES_3D)
    auto request = creation_context(params, 4);
    request.kind = string(params, "kind").toStdString();
    const auto run = [&](const AutomationState& at) { return editor.automation.create_particle_object(at, request); };
    PropertyEditRequest values;  // SDK-2a: `values` in the creation's undo step.
    if (creation_values(params, values))
      return hierarchy_receipt(editor.automation.create_with_values(expected, run, std::move(values)), editor);
    return hierarchy_receipt(run(expected), editor);
#else
    throw Error("unsupported_platform", "This build has no 3D particle runtime, so the Create menu does not offer them either");
#endif
  }
  const auto kind = string(params, "kind");
  if (kind != "gradient" && kind != "avoid_objects" && kind != "surface_objects" && kind != "form_objects")
    throw Error("invalid_request", "Unknown particle edit kind");
  ParticleEditReceipt native;
  if (kind == "avoid_objects" || kind == "surface_objects" || kind == "form_objects") {
    ParticleObjectsRequest request;
    request.role = kind == "avoid_objects" ? Particle3DRole::avoid :
        kind == "surface_objects" ? Particle3DRole::surface_follow : Particle3DRole::form;
    request.targets = ids(params, "targets", true);
    request.objects = ids(params, "objects", false);
    native = editor.automation.set_particle_objects(expected, request);
  } else {
    native = editor.automation.set_particle_gradient(expected, gradient_request(params));
  }
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return with_refusal(result, *native.refusal, native.refused);
  result["status"] = "committed";
  result["committed"] = true;
  result["kind"] = kind;
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}
}  // namespace vecto_desktop::automation
