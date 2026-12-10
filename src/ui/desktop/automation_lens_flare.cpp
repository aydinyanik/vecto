#include "automation_lens_flare.hpp"
#include "automation_appearance.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_lens_flare.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "../windows/lens_flare_preset_store.hpp"
#include <QtCore/QJsonArray>
#include <algorithm>
#include <array>
#include <cmath>

namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
constexpr int kReceiptRefusals = 48;  // receipts stay within the 16 KiB retention reservation
constexpr std::array kEditKinds{"add",        "remove",       "duplicate",       "move",         "rename",
                                "set",        "apply_look",   "add_occluder",    "remove_occluder", "set_occluder",
                                "vary",       "group",        "ungroup",         "set_group",    "join_group",
                                "apply_preset", "merge_preset"};

bool present(const QJsonObject& o, const QString& key) {
  return o.contains(key) && !o.value(key).isNull();
}

std::size_t index(const QJsonObject& o, const QString& key) {
  const auto v = number(o, key);
  if (v < 0 || v > 1e9 || std::floor(v) != v) throw Error("invalid_request", "Indices are nonnegative integers");
  return static_cast<std::size_t>(v);
}

std::string id(const QJsonObject& o, const QString& key) {
  return string(o, key).toStdString();
}

EffectRef effect_ref(const QJsonValue& item) {
  if (!item.isObject()) throw Error("invalid_request", "A Lens Flare FX reference is {style, effect}");
  const auto o = item.toObject();
  return {id(o, "style"), id(o, "effect")};
}

QJsonValue color_value(const Color& color) {
  return value(AnimationValue{color});
}

template <std::size_t N>
QJsonValue optional_token(const std::optional<LensFlareLook>& look, const std::array<std::string_view, N>& tokens) {
  return look ? QJsonValue(text(tokens[static_cast<std::size_t>(*look)])) : QJsonValue();
}

AnimationValue element_value(const QJsonValue& v) {
  if (v.isBool()) return v.toBool();
  if (v.isDouble() && std::isfinite(v.toDouble())) return v.toDouble();
  if (v.isObject()) return protocol_color(v);
  // Textured (LF-5): a library texture name or an image ID ("" or null: none).
  if (v.isString() && v.toString().size() <= 64) return v.toString().toStdString();
  if (v.isNull()) return std::string{};
  throw Error("invalid_request", "Element values are numbers, Booleans, colour objects or texture/image text");
}

QJsonObject refused(QJsonObject result, const EffectEditReceipt& native) {
  result["error"] = QJsonObject{{"code", text(native.refusal->code)}, {"message", text(native.refusal->message)}};
  QJsonArray items;
  for (const auto& item : native.refused) {
    if (items.size() == kReceiptRefusals) break;
    QJsonObject entry{{"target", text(item.target)}, {"code", text(item.code)}};
    if (!item.property.empty()) entry["parameter"] = text(item.property);
    items.append(entry);
  }
  result["refused"] = items;
  result["refused_count"] = static_cast<int>(native.refused.size());
  return result;
}

QJsonArray kinds_of(LensFlareFamily family) {
  QJsonArray kinds;
  for (std::size_t i = 0; i < lens_flare_element_kind_names.size(); ++i)
    if (lens_flare_family_applies(family, static_cast<LensFlareElementKind>(i)))
      kinds.append(text(lens_flare_element_kind_names[i]));
  return kinds;
}

// The element fields `lens_flare_edit` kind "set" takes, with ranges and the families they act on.
QJsonArray element_parameters() {
  QJsonArray parameters;
  for (const auto& p : lens_flare_element_properties())
    parameters.append(QJsonObject{{"field", text(p.field)}, {"label", text(p.label)}, {"type", "number"},
        {"minimum", p.minimum}, {"maximum", p.maximum}, {"default", p.default_value}, {"kinds", kinds_of(p.family)}});
  for (const auto& p : lens_flare_element_integers())
    parameters.append(QJsonObject{{"field", text(p.field)}, {"label", text(p.label)}, {"type", "integer"},
        {"minimum", p.minimum}, {"maximum", p.maximum}, {"default", p.default_value}, {"kinds", kinds_of(p.family)}});
  parameters.append(QJsonObject{{"field", "enabled"}, {"label", "Enabled"}, {"type", "boolean"},
                                {"kinds", kinds_of(LensFlareFamily::all)}});
  parameters.append(QJsonObject{{"field", "color"}, {"label", "Color"}, {"type", "color"},
                                {"kinds", kinds_of(LensFlareFamily::all)}});
  QJsonArray aperture_kinds;
  for (std::size_t i = 0; i < lens_flare_element_kind_names.size(); ++i)
    if (lens_flare_uses_aperture(static_cast<LensFlareElementKind>(i)))
      aperture_kinds.append(text(lens_flare_element_kind_names[i]));
  parameters.append(QJsonObject{{"field", "use_aperture"}, {"label", "Use Lens Aperture"}, {"type", "boolean"},
                                {"kinds", aperture_kinds}});
  QJsonArray facing_kinds;
  for (std::size_t i = 0; i < lens_flare_element_kind_names.size(); ++i)
    if (lens_flare_faces_light(static_cast<LensFlareElementKind>(i)))
      facing_kinds.append(text(lens_flare_element_kind_names[i]));
  parameters.append(QJsonObject{{"field", "face_light"}, {"label", "Face Light"}, {"type", "boolean"},
                                {"default", true}, {"kinds", facing_kinds}});
  // Textured (LF-5) and the ghosts' Texture inside (LF-7): Texture also takes a library
  // name (lens_flare_textures) or "none"; Image a document image ID ("" for the Texture).
  QJsonArray texture_kinds;
  for (std::size_t i = 0; i < lens_flare_element_kind_names.size(); ++i)
    if (lens_flare_uses_texture(static_cast<LensFlareElementKind>(i)))
      texture_kinds.append(text(lens_flare_element_kind_names[i]));
  parameters.append(QJsonObject{{"field", "image"}, {"label", "Image"}, {"type", "reference"},
                                {"kinds", texture_kinds}});
  return parameters;
}

QJsonObject element_json(const LensFlareElement& element, std::size_t at, const std::vector<std::string>& animated) {
  QJsonObject parameters;
  for (const auto& p : lens_flare_element_properties())
    if (lens_flare_family_applies(p.family, element.kind)) parameters[text(p.field)] = element.*p.member;
  for (const auto& p : lens_flare_element_integers())
    if (lens_flare_family_applies(p.family, element.kind)) parameters[text(p.field)] = element.*p.member;
  QJsonArray ramp;
  for (const auto& stop : element.ramp) {
    QJsonObject described{{"id", text(stop.id.text())}, {"offset", stop.offset}, {"color", color_value(stop.color)}};
    write_gradient_stop_shape(described, stop);
    ramp.append(described);
  }
  if (lens_flare_uses_aperture(element.kind)) parameters["use_aperture"] = element.use_aperture;
  if (lens_flare_faces_light(element.kind)) parameters["face_light"] = element.face_light;
  if (lens_flare_uses_texture(element.kind)) {
    parameters["texture_name"] = element.texture < 0
        ? QJsonValue(QStringLiteral("none"))
        : QJsonValue(text(lens_flare_optical_texture_names[std::size_t(element.texture)]));
    parameters["image"] = element.image ? QJsonValue(text(element.image->text())) : QJsonValue();
  }
  // Response curves as [position, value] points ([] is flat).
  QJsonObject curves;
  for (const auto& curve : lens_flare_curves()) {
    QJsonArray points;
    for (const auto& point : element.*curve.member) points.append(QJsonArray{point.position, point.value});
    curves[text(curve.field)] = points;
  }
  // The element's tracks, relative to the element ("amount", "stop.<id>.color").
  QJsonArray keyed;
  for (const auto& field : animated)
    if (const auto address = parse_lens_flare_element_field(field); address && address->element == element.id)
      keyed.append(text(field.substr(kLensFlareElementPrefix.size() + element.id.text().size() + 1)));
  const auto kind = static_cast<std::size_t>(element.kind);
  return {{"id", text(element.id.text())}, {"index", static_cast<qint64>(at)},
          {"kind", text(lens_flare_element_kind_names[kind])}, {"kind_name", text(lens_flare_element_kind_labels[kind])},
          {"name", text(element.name)}, {"enabled", element.enabled}, {"amount", element.amount},
          {"group", element.group ? QJsonValue(text(element.group->text())) : QJsonValue()},
          {"parameters", parameters}, {"color", color_value(element.color)}, {"ramp", ramp}, {"curves", curves},
          {"animated", keyed}};
}
// Element groups (LF-2b): {id, index, name, enabled, parameters, tint, members, animated}.
QJsonArray groups_json(const LensFlareSettings& settings, const std::vector<std::string>& animated) {
  QJsonArray result;
  for (std::size_t at = 0; at < settings.groups.size(); ++at) {
    const auto& group = settings.groups[at];
    QJsonObject parameters;
    for (const auto& p : lens_flare_group_properties()) parameters[text(p.field)] = group.*p.member;
    QJsonArray members;
    for (const auto& element : settings.elements)
      if (element.group == group.id) members.append(text(element.id.text()));
    const auto prefix = lens_flare_group_field(group.id, {});
    QJsonArray keyed;
    for (const auto& field : animated)
      if (field.starts_with(prefix)) keyed.append(text(std::string_view(field).substr(prefix.size())));
    result.append(QJsonObject{{"id", text(group.id.text())}, {"index", static_cast<qint64>(at)},
        {"name", text(group.name)}, {"enabled", group.enabled}, {"parameters", parameters},
        {"tint", color_value(group.tint)}, {"members", members}, {"animated", keyed}});
  }
  return result;
}
// The group fields `lens_flare_edit` kind "set_group" takes.
QJsonArray group_parameters() {
  QJsonArray parameters;
  for (const auto& p : lens_flare_group_properties())
    parameters.append(QJsonObject{{"field", text(p.field)}, {"label", text(p.label)}, {"type", "number"},
        {"minimum", p.minimum}, {"maximum", p.maximum}, {"default", p.default_value}});
  parameters.append(QJsonObject{{"field", "enabled"}, {"label", "Enabled"}, {"type", "boolean"}});
  parameters.append(QJsonObject{{"field", "tint"}, {"label", "Tint"}, {"type", "color"}});
  return parameters;
}
// Mask-object occluder slots: {id, object (null for an empty slot), animated}.
QJsonArray occluders_json(const std::vector<LensFlareOccluder>& occluders, const std::vector<std::string>& animated) {
  QJsonArray result;
  for (const auto& occluder : occluders) {
    const bool keyed = std::ranges::find(animated, lens_flare_occluder_field(occluder.id)) != animated.end();
    result.append(QJsonObject{{"id", text(occluder.id.text())},
        {"object", occluder.object ? QJsonValue(text(occluder.object->text())) : QJsonValue()}, {"animated", keyed}});
  }
  return result;
}
}  // namespace

QJsonObject describe_lens_flares(EditorServices& editor, const QJsonObject& params) {
  if (!params.value("effects").isArray()) throw Error("invalid_request", "effects is an array of {style, effect}");
  const auto list = params.value("effects").toArray();
  if (list.size() > static_cast<qsizetype>(kLensFlareDescribed)) throw Error("limit_exceeded", "Name 1 to 16 Lens Flare FX");
  std::vector<EffectRef> refs;
  for (const auto& item : list) refs.push_back(effect_ref(item));
  const auto native = editor.automation.describe_lens_flares(refs);
  QJsonObject result{{"state", state(native.state)}, {"consistency", "authored_base_values"},
                     {"order", "elements_back_to_front"}};
  if (native.refusal) {
    result["error"] = QJsonObject{{"code", text(native.refusal->code)}, {"message", text(native.refusal->message)}};
    QJsonArray items;
    for (const auto& item : native.refused) items.append(QJsonObject{{"target", text(item.target)}, {"code", text(item.code)}});
    result["refused"] = items;
    return result;
  }
  QJsonArray effects;
  for (const auto& d : native.effects) {
    QJsonArray elements;
    for (std::size_t i = 0; i < d.settings.elements.size(); ++i)
      elements.append(element_json(d.settings.elements[i], i, d.animated));
    const auto* preset = vecto::ui::windows::LensFlarePresetStore::shared().matching(d.settings);
    // Bright Spots (LF-4b): the asynchronous detection report (no readback in the render).
    QJsonArray spots;
    for (const auto& spot : d.spots) spots.append(QJsonArray{spot.x, spot.y});
    effects.append(QJsonObject{{"style", text(d.ref.style)}, {"effect", text(d.effect.text())},
        {"preset", preset ? QJsonValue(text(preset->id)) : QJsonValue()},
        {"definition", text(d.definition.text())}, {"enabled", d.enabled},
        {"look", optional_token(d.look, lens_flare_look_names)}, {"look_name", optional_token(d.look, lens_flare_look_labels)},
        {"element_count", static_cast<qint64>(d.settings.elements.size())}, {"elements", elements},
        {"groups", groups_json(d.settings, d.animated)},
        {"occluders", occluders_json(d.occluders, d.animated)}, {"field_occluders", static_cast<qint64>(d.field_occluders)},
        {"occlusion_target", text(kLensFlareOcclusionTarget)}, {"lights", static_cast<qint64>(d.lights)},
        {"source_kind", text(d.source_kind)}, {"spot_candidates", static_cast<qint64>(d.spot_candidates)},
        {"detected_lights", d.detected_lights ? QJsonValue(static_cast<qint64>(*d.detected_lights)) : QJsonValue()},
        {"spots", spots}, {"spots_current", d.spots_current},
        {"spots_spaced", static_cast<qint64>(d.spots_spaced)}, {"spots_over_max", static_cast<qint64>(d.spots_over_max)}});
  }
  QJsonArray looks, kinds;
  for (std::size_t i = 0; i < lens_flare_look_names.size(); ++i)
    looks.append(QJsonObject{{"look", text(lens_flare_look_names[i])}, {"name", text(lens_flare_look_labels[i])}});
  for (std::size_t i = 0; i < lens_flare_element_kind_names.size(); ++i)
    kinds.append(QJsonObject{{"kind", text(lens_flare_element_kind_names[i])},
                             {"name", text(lens_flare_element_kind_labels[i])}});
  result["effects"] = effects;
  result["looks"] = looks;
  result["element_kinds"] = kinds;
  result["element_parameters"] = element_parameters();
  QJsonArray curves;
  for (const auto& curve : lens_flare_curves())
    curves.append(QJsonObject{{"field", text(curve.field)}, {"name", text(curve.label)}, {"input", text(curve.input)}});
  result["response_curves"] = curves;
  result["element_limit"] = static_cast<qint64>(kLensFlareMaxElements);
  result["group_parameters"] = group_parameters();
  result["group_limit"] = static_cast<qint64>(kLensFlareMaxGroups);
  return result;
}

bool lens_flare_method(const QString& method) {
  return method == "lens_flare_edit" || method == "lens_flare_preset_edit";
}

QJsonObject lens_flare_mutation(const QJsonObject& params, EditorServices& editor) {
  LensFlareEditRequest request;
  const auto kind = string(params, "kind");
  std::size_t token = 0;
  while (token < kEditKinds.size() && kind != QLatin1String(kEditKinds[token])) ++token;
  if (token == kEditKinds.size()) throw Error("invalid_request", "Unknown enumeration token");
  request.kind = static_cast<LensFlareEditKind>(token);
  request.effect = effect_ref(params.value("effect"));
  const bool occluder = request.kind == LensFlareEditKind::add_occluder ||
      request.kind == LensFlareEditKind::remove_occluder || request.kind == LensFlareEditKind::set_occluder;
  const bool group_kind = request.kind == LensFlareEditKind::group || request.kind == LensFlareEditKind::ungroup ||
      request.kind == LensFlareEditKind::set_group;
  const bool preset_kind =
      request.kind == LensFlareEditKind::apply_preset || request.kind == LensFlareEditKind::merge_preset;
  if (!occluder && !group_kind && !preset_kind && request.kind != LensFlareEditKind::add &&
      request.kind != LensFlareEditKind::apply_look && request.kind != LensFlareEditKind::vary)
    request.element = id(params, "element");
  if (request.kind == LensFlareEditKind::ungroup || request.kind == LensFlareEditKind::set_group ||
      (request.kind == LensFlareEditKind::join_group && present(params, "group")))
    request.group = id(params, "group");
  if (request.kind == LensFlareEditKind::remove_occluder || request.kind == LensFlareEditKind::set_occluder)
    request.occluder = id(params, "occluder");
  if (request.kind == LensFlareEditKind::add_occluder ||
      (request.kind == LensFlareEditKind::set_occluder && present(params, "object")))
    request.object = id(params, "object");
  if (present(params, "index")) request.index = index(params, "index");
  switch (request.kind) {
    case LensFlareEditKind::add: {
      const auto name = string(params, "element_kind", 64).toStdString();
      const auto parsed = parse_lens_flare_enum<LensFlareElementKind>(name);
      if (!parsed) throw Error("invalid_request", "element_kind is glow, streak, ghost_chain or lens_dirt");
      request.element_kind = *parsed;
      break;
    }
    case LensFlareEditKind::rename:
      request.name = string(params, "name", 256).toStdString();
      break;
    case LensFlareEditKind::apply_look:
      request.look = string(params, "look", 64).toStdString();
      break;
    case LensFlareEditKind::apply_preset:
    case LensFlareEditKind::merge_preset: {
      // The gallery's Apply / Add Its Elements: a built-in or user preset by ID.
      const auto preset = string(params, "preset", 64).toStdString();
      const auto* found = vecto::ui::windows::LensFlarePresetStore::shared().find(preset);
      if (!found) throw Error("not_found", ("No Lens Flare preset " + preset).c_str());
      request.preset = found->values;
      if (present(params, "keep")) {
        if (!params.value("keep").isBool()) throw Error("invalid_request", "keep is true or false");
        request.keep = params.value("keep").toBool();
      }
      break;
    }
    case LensFlareEditKind::set: {
      if (present(params, "parameters")) {
        const auto values = object(params, "parameters");
        if (values.size() > static_cast<qsizetype>(kLensFlareElementParameters))
          throw Error("limit_exceeded", "At most 48 element fields");
        for (auto it = values.begin(); it != values.end(); ++it) {
          if (it.key().size() > 64) throw Error("invalid_request", "Element field names are bounded");
          request.parameters.emplace_back(it.key().toStdString(), element_value(it.value()));
        }
      }
      if (present(params, "ramp")) {
        if (!params.value("ramp").isArray()) throw Error("invalid_request", "ramp is an array of {offset, color}");
        const auto stops = params.value("ramp").toArray();
        if (stops.size() > static_cast<qsizetype>(kLensFlareMaxRampStops)) throw Error("limit_exceeded", "At most 16 ramp stops");
        auto& ramp = request.ramp.emplace();
        for (const auto& stop : stops) {
          if (!stop.isObject()) throw Error("invalid_request", "A ramp stop is {offset, color}");
          const auto o = stop.toObject();
          GradientStop value{{}, number(o, "offset"), protocol_color(o.value("color"))};
          read_gradient_stop_shape(o, value);
          ramp.push_back(std::move(value));
        }
      }
      // Response curves: {"center_response": [[position, value], ...], ...}; [] is flat.
      if (present(params, "curves")) {
        const auto curves = object(params, "curves");
        if (curves.size() > static_cast<qsizetype>(lens_flare_curves().size()))
          throw Error("limit_exceeded", "At most 3 response curves");
        for (auto it = curves.begin(); it != curves.end(); ++it) {
          if (!it.value().isArray()) throw Error("invalid_request", "A curve is an array of [position, value] points");
          const auto points = it.value().toArray();
          if (points.size() > static_cast<qsizetype>(kLensFlareMaxCurvePoints))
            throw Error("limit_exceeded", "At most 16 curve points");
          std::vector<std::pair<double, double>> parsed;
          for (const auto& point : points) {
            const auto pair = point.toArray();
            if (!point.isArray() || pair.size() != 2 || !pair[0].isDouble() || !pair[1].isDouble())
              throw Error("invalid_request", "A curve point is [position, value]");
            parsed.emplace_back(pair[0].toDouble(), pair[1].toDouble());
          }
          request.curves.emplace_back(it.key().toStdString(), std::move(parsed));
        }
      }
      break;
    }
    case LensFlareEditKind::group: {
      if (!params.value("elements").isArray()) throw Error("invalid_request", "elements is an array of element IDs");
      const auto members = params.value("elements").toArray();
      if (members.size() > static_cast<qsizetype>(kLensFlareMaxElements))
        throw Error("limit_exceeded", "At most 32 elements");
      for (const auto& member : members) {
        if (!member.isString()) throw Error("invalid_request", "elements is an array of element IDs");
        request.elements.push_back(member.toString().toStdString());
      }
      if (present(params, "name")) request.name = string(params, "name", 256).toStdString();
      break;
    }
    case LensFlareEditKind::set_group: {
      if (present(params, "name")) request.name = string(params, "name", 256).toStdString();
      if (present(params, "parameters")) {
        const auto values = object(params, "parameters");
        if (values.size() > 8) throw Error("limit_exceeded", "At most 8 group fields");
        for (auto it = values.begin(); it != values.end(); ++it) {
          if (it.key().size() > 64) throw Error("invalid_request", "Group field names are bounded");
          request.parameters.emplace_back(it.key().toStdString(), element_value(it.value()));
        }
      }
      break;
    }
    case LensFlareEditKind::vary: {
      const auto seed = present(params, "seed") ? number(params, "seed") : 1.;
      if (seed < 0 || seed > 4294967295. || std::floor(seed) != seed)
        throw Error("invalid_request", "seed is a whole number from 0 to 4294967295");
      request.seed = static_cast<std::uint32_t>(seed);
      break;
    }
    default:
      break;
  }
  const auto native = editor.automation.edit_lens_flare(state(object(params, "expected"), editor.automation.state()), request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return refused(result, native);
  QJsonArray created;
  for (const auto& element : native.created) created.append(text(element.text()));
  result["status"] = "committed";
  result["committed"] = true;
  result["kind"] = kind;
  result["created"] = created;
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}
}  // namespace vecto_desktop::automation
