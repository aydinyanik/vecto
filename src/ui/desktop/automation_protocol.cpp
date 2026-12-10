#include "automation_protocol.hpp"
#include "vecto/core/automation_types.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/property_definitions.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace vecto_desktop::automation {
using namespace vecto::core;
QString text(std::string_view s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }

void read_gradient_stop_shape(const QJsonObject& stop, GradientStop& target) {
  if (stop.contains("interpolation")) {
    const auto name = stop.value("interpolation").toString().toStdString();
    const auto interpolation = stop.value("interpolation").isString()
        ? parse_gradient_stop_interpolation(name) : std::nullopt;
    if (!interpolation) throw Error("invalid_value", "interpolation is linear, smooth, ease_in, ease_out or sharp");
    target.interpolation = *interpolation;
  }
  if (stop.contains("midpoint")) {
    const double midpoint = number(stop, "midpoint");
    if (midpoint < kGradientMidpointMinimum || midpoint > kGradientMidpointMaximum)
      throw Error("out_of_range", "midpoint is between 0.05 and 0.95");
    target.midpoint = midpoint;
  }
}

void write_gradient_stop_shape(QJsonObject& stop, const GradientStop& source) {
  stop.insert("interpolation", text(gradient_stop_interpolation_name(source.interpolation)));
  stop.insert("midpoint", source.midpoint);
}
QString string(const QJsonObject& o, const QString& key, int maximum) {
  const auto v = o.value(key);
  if (!v.isString() || v.toString().isEmpty() || v.toString().toUtf8().size() > maximum)
    throw Error("invalid_request", "Expected a bounded nonempty string");
  return v.toString();
}
double number(const QJsonObject& o, const QString& key) {
  const auto v = o.value(key);
  if (!v.isDouble() || !std::isfinite(v.toDouble())) throw Error("invalid_request", "Expected a finite number");
  return v.toDouble();
}
QJsonObject object(const QJsonObject& o, const QString& key) {
  if (!o.value(key).isObject()) throw Error("invalid_request", "Expected an object");
  return o.value(key).toObject();
}
namespace {
std::uint64_t counter(const QJsonObject& o, const QString& key) {
  const auto s = string(o, key, 20);
  bool ok{};
  const auto n = s.toULongLong(&ok);
  if (!ok || QString::number(n) != s) throw Error("invalid_request", "Expected a decimal generation string");
  return n;
}
AnimationValue parse_value(const QJsonObject& o) {
  const auto type = string(o, "type");
  if (type == "number") return number(o, "value");
  if (type != "color" || string(o, "encoding") != "srgb")
    throw Error("unsupported_value", "Use a number or explicitly tagged straight sRGB color");
  const auto rgba = o.value("rgba").toArray();
  if (rgba.size() != 4) throw Error("invalid_request", "Color requires four floating components");
  for (const auto& c : rgba)
    if (!c.isDouble() || !std::isfinite(c.toDouble())) throw Error("invalid_request", "Color components must be finite");
  return Color{rgba[0].toDouble(), rgba[1].toDouble(), rgba[2].toDouble(), rgba[3].toDouble()};
}
QString quality(EvaluationQuality q) {
  if (q == EvaluationQuality::final) return "final";
  return q == EvaluationQuality::interactive ? "interactive" : "preview";
}
}
QJsonObject state(const AutomationState& s) {
  return {{"document", text(s.document.text())}, {"artboard", text(s.artboard.text())},
      {"session", QString::number(s.session)}, {"restoration", QString::number(s.restoration)},
      {"revision", QString::number(s.revision)}, {"history", QString::number(s.history)},
      {"selection", QString::number(s.selection)}, {"frame", s.frame}, {"auto_key", s.auto_key}};
}
AutomationState state(const QJsonObject& o, const AutomationState& current) {
  if (string(o, "document") != text(current.document.text()) || string(o, "artboard") != text(current.artboard.text()))
    throw Error("stale_context", "The selected document or artboard changed");
  const auto frame = number(o, "frame");
  if (std::floor(frame) != frame || frame < std::numeric_limits<std::int32_t>::min() ||
      frame > std::numeric_limits<std::int32_t>::max() || !o.value("auto_key").isBool())
    throw Error("invalid_request", "Invalid editing context");
  return {current.document, current.artboard,
      counter(o, "session"), counter(o, "restoration"), counter(o, "revision"), counter(o, "history"),
      counter(o, "selection"), static_cast<std::int32_t>(frame), o.value("auto_key").toBool()};
}
QJsonObject value(const AnimationValue& v) {
  if (const auto* n = std::get_if<double>(&v)) return {{"type", "number"}, {"value", *n}};
  if (const auto* c = std::get_if<Color>(&v)) {
    // Reuse the persisted encoding vocabulary, never the process-local enum ordinal.
    const auto serialized = color_serialized(*c);
    QJsonObject result{{"type", "color"}, {"encoding", text(serialized.substr(0, serialized.find(' ')))}};
    if (color_space_ink(c->space)) { result["ink"] = text(c->ink.text()); result["tint"] = c->red; }
    else if (color_space_cmyk(c->space)) result["cmyk"] = QJsonArray{c->red, c->green, c->blue, c->black};
    else if (color_space_lab(c->space)) result["lab"] = QJsonArray{c->red, c->green, c->blue};
    else result["rgba"] = QJsonArray{c->red, c->green, c->blue, c->alpha};
    if (!result.contains("rgba")) result["alpha"] = c->alpha;
    return result;
  }
  throw Error("unsupported_value", "The requested value type is outside this capability");
}
std::vector<RectangleStep> steps(const QJsonObject& o) {
  if (!o.value("steps").isArray()) throw Error("invalid_request", "steps must be an array");
  const auto input = o.value("steps").toArray();
  if (input.isEmpty() || input.size() > 32) throw Error("limit_exceeded", "A batch requires 1 to 32 steps");
  std::vector<RectangleStep> result;
  result.reserve(static_cast<std::size_t>(input.size()));
  for (const auto& entry : input) {
    if (!entry.isObject()) throw Error("invalid_request", "Every step must be an object");
    const auto step = entry.toObject();
    const auto kind = string(step, "kind");
    RectangleStep decoded;
    decoded.target = string(step, "target", 64).toStdString();
    if (kind == "create") {
      if (step.size() != 2) throw Error("invalid_request", "Create accepts kind and target only");
    } else {
      if (kind != "set" && kind != "key") throw Error("unsupported_operation", "Unknown rectangle step");
      decoded.kind = kind == "set" ? RectangleStepKind::set : RectangleStepKind::key;
      decoded.property = string(step, "property").toStdString();
      decoded.value = parse_value(object(step, "value"));
      if (decoded.kind == RectangleStepKind::key) {
        decoded.frame = number(step, "frame");
        const auto interpolation = string(step, "interpolation");
        if (interpolation != "step" && interpolation != "linear" && interpolation != "spline")
          throw Error("invalid_request", "Unknown interpolation");
        decoded.interpolation = interpolation == "step" ? AnimationInterpolation::step :
            interpolation == "linear" ? AnimationInterpolation::linear : AnimationInterpolation::spline;
      }
      if (step.size() != (decoded.kind == RectangleStepKind::key ? 6 : 4))
        throw Error("invalid_request", "Unknown rectangle step fields");
    }
    result.push_back(std::move(decoded));
  }
  return result;
}
QJsonObject receipt(const RectangleReceipt& r) {
  QJsonArray changes, selection;
  int applied{}, unchanged{}, refused{};
  for (const auto& s : r.steps) {
    const bool changed = s.change == AutomationChange::applied;
    if (changed) ++applied;
    else if (s.change == AutomationChange::refused) ++refused;
    else ++unchanged;
    QJsonObject item{{"owner", text(s.address.owner.text())}, {"property", text(s.address.property)},
        {"status", changed ? "applied" : s.change == AutomationChange::refused ? "refused" : "unchanged"}};
    if (!s.reason.empty()) item["reason"] = text(s.reason);
    if (s.key) { item["track"] = text(s.key->track.text()); item["key"] = text(s.key->key.text()); }
    changes.append(item);
  }
  for (const auto id : r.selection) selection.append(text(id.text()));
  return {{"status", r.committed ? "committed" : "refused"}, {"committed", r.committed},
      {"message", text(r.result.message)}, {"aliases", r.committed ? QJsonObject{{text(r.alias), text(r.created.text())}} : QJsonObject{}},
      {"steps", changes}, {"counts", QJsonObject{{"applied", applied}, {"unchanged", unchanged}, {"skipped", 0}, {"refused", refused}}},
      {"selection", selection}, {"state", state(r.state)}, {"history_domain", "document"}};
}
QJsonArray properties() {
  QJsonArray result;
  QJsonArray encodings;
  for (const auto profile : kColorProfiles) {
    const auto name = text(color_profile_name(profile));
    encodings.append(name); encodings.append("linear-" + name);
  }
  for (const auto* name : {"cie-lab-d50", "cmyk", "ink"}) encodings.append(name);
  for (const auto id : AutomationCommands::rectangle_properties()) {
    const auto* definition = find_property_definition(id);
    if (!definition) throw Error("internal_error", "Missing native property definition");
    result.append(QJsonObject{{"id", text(id)}, {"label", text(definition->label)},
        {"type", id == kBaseFillColor ? "color" : "number"}, {"animatable", true},
        {"minimum", definition->minimum}, {"maximum", definition->maximum}, {"step", definition->step},
        {"decimals", definition->decimals}, {"display_scale", definition->display_scale}, {"scope", "new_root_rectangle"},
        {"unit", text(definition->unit)}, {"space", id == kBaseFillColor ? "color" : "artboard_local"},
        {"read_encodings", id == kBaseFillColor ? encodings : QJsonArray{}},
        {"write_encodings", id == kBaseFillColor ? QJsonArray{"srgb"} : QJsonArray{}}});
  }
  return result;
}
QJsonArray inspect(const Document& d, const QJsonObject& o) {
  if (!o.value("targets").isArray()) throw Error("invalid_request", "Explicit inspection targets are required");
  const auto targets = o.value("targets").toArray();
  if (targets.isEmpty() || targets.size() > 64) throw Error("limit_exceeded", "Inspection requires 1 to 64 targets");
  QJsonArray result;
  int count{};
  for (const auto& item : targets) {
    if (!item.isObject()) throw Error("invalid_request", "Invalid inspection target");
    const auto target = item.toObject();
    const auto requested_owner = string(target, "owner").toStdString();
    const auto& primitives = d.primitives();
    const auto found = std::ranges::find_if(primitives, [&](const auto& primitive) { return primitive.id.text() == requested_owner; });
    if (found == primitives.end()) throw Error("not_found", "Inspection primitive does not exist in this snapshot");
    // Resolve existing IDs rather than interning untrusted strings in the process-wide table.
    const auto owner = found->id;
    const auto requested = target.value("properties").toArray();
    if (requested.isEmpty()) throw Error("invalid_request", "Explicit properties are required");
    QJsonObject values;
    for (const auto& p : requested) {
      if (++count > 128) throw Error("limit_exceeded", "Inspection exceeds 128 property values");
      const auto id = p.toString().toStdString();
      if (std::ranges::find(AutomationCommands::rectangle_properties(), id) == AutomationCommands::rectangle_properties().end())
        throw Error("unsupported_property", "Property is outside this capability");
      const auto v = animation_base_value(d, owner, id);
      if (!v) throw Error("ineligible_property", "Property is unavailable for this owner");
      values[text(id)] = value(*v);
    }
    result.append(QJsonObject{{"owner", text(owner.text())}, {"type", text(automation_node_type(d, owner).type)}, {"values", values}});
  }
  return result;
}
QJsonObject document(EditorServices& editor) {
  QJsonArray selection;
  for (const auto id : editor.session.selection().ordered) selection.append(text(id.text()));
  return {{"open", editor.session.document_open()}, {"state", state(editor.automation.state())},
      {"selection", selection}, {"busy", editor.automation.busy()}, {"playing", editor.timeline.playing()},
      {"dirty", editor.session.dirty()}, {"history_domain", "document"}};
}
QJsonObject inspect(EditorServices& editor, const QJsonObject& o) {
  const auto consistency = string(o, "consistency");
  const auto current = editor.automation.state();
  if (consistency == "authored") return {{"consistency", consistency}, {"state", state(current)},
      {"values", inspect(editor.session.document(), o)}};
  if (consistency != "latest_published") throw Error("unsupported_consistency", "Use authored or latest_published");
  const auto& scene = editor.frame.scene();
  const auto* sampled = editor.frame.sampled_document();
  if (!sampled) throw Error("not_ready", "No sampled frame has been published");
  return {{"consistency", consistency}, {"values", inspect(*sampled, o)},
      {"document", text(sampled->id().text())}, {"revision", QString::number(scene.document_generation)},
      {"generation", QString::number(editor.evaluation.frame_generation())}, {"frame", scene.playback.frame},
      {"quality", quality(scene.quality)}, {"pending", scene.document_generation != current.revision || scene.playback.frame != current.frame}};
}
} // namespace vecto_desktop::automation
