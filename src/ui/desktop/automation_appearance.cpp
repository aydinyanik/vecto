#include "automation_appearance.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_appearance.hpp"
#include "vecto/core/blend_color_space.hpp"
#include "vecto/core/blend_mode.hpp"
#include "vecto/core/data_gradient_field.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/published_frame.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/stroke_animation.hpp"
#include <QtCore/QJsonArray>
#include <array>
#include <cmath>

namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
// Receipts stay within the 16 KiB per-record retention reservation.
constexpr int kReceiptRefusals = 48;
constexpr std::array kKinds{"add", "duplicate", "remove", "move", "set", "paint", "material", "gradient", "component", "source"};
constexpr std::array kEntryKinds{"fill", "stroke"};
constexpr std::array kEntryParts{"all", "anchors", "handles", "lines"};  // AppearancePart order
constexpr std::array kComponents{"lightness", "chroma", "hue", "alpha"};

template <std::size_t N>
std::size_t token(const QJsonObject& o, const QString& key, const std::array<const char*, N>& tokens) {
  const auto value = string(o, key);
  for (std::size_t i = 0; i < N; ++i) if (value == tokens[i]) return i;
  throw Error("invalid_request", "Unknown enumeration token");
}
bool present(const QJsonObject& o, const QString& key) { return o.contains(key) && !o.value(key).isNull(); }
std::size_t index(const QJsonObject& o, const QString& key) {
  const auto v = number(o, key);
  if (v < 0 || v > 1e9 || std::floor(v) != v) throw Error("invalid_request", "Indices are nonnegative integers");
  return static_cast<std::size_t>(v);
}
std::string id(const QJsonObject& o, const QString& key) { return string(o, key).toStdString(); }
// A stroke mode's token (`inside`, `round`, `bevel`, ...).
template <typename T>
QString mode_name(T value) {
  for (const auto& [mode, name] : stroke_animation_modes<T>()) if (mode == value) return name;
  return {};
}
template <typename T>
T parse_mode(const QJsonValue& v) {
  if (v.isString())
    for (const auto& [mode, name] : stroke_animation_modes<T>()) if (v.toString() == name) return mode;
  throw Error("invalid_request", "Unknown stroke mode token");
}
// An explicit colour object: an RGB encoding with `rgba`, `cie-lab-d50` with `lab` + `alpha`, or `cmyk`
// with `cmyk` + `alpha`; parsed through the persisted encoding vocabulary.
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
QJsonValue plain(const AppearanceFieldValue& v) {
  if (const auto* n = std::get_if<double>(&v)) return *n;
  if (const auto* b = std::get_if<bool>(&v)) return *b;
  if (const auto* s = std::get_if<std::string>(&v)) return text(*s);
  QJsonArray values;
  for (const auto x : std::get<std::vector<double>>(v)) values.append(x);
  return values;
}
QJsonValue optional_id(const std::optional<Uuid>& value) { return value ? QJsonValue(text(value->text())) : QJsonValue(); }
QJsonObject paint(const FillMaterialIntent& m) {
  const auto& t = m.mapping_transform;
  QJsonObject result{{"type", text(fill_material_type_name(m.type))}, {"mapping_space", text(mapping_space_name(m.mapping_space))},
      {"mapping_transform", QJsonArray{t.a, t.b, t.c, t.d, t.tx, t.ty}}, {"extend", text(gradient_extend_mode_name(m.extend))},
      {"interpolation", text(blend_color_space_name(m.interpolation))}, {"longest_hue_route", m.longest_hue_route},
      {"ramp_offset", m.ramp_offset}, {"ramp_scale", m.ramp_scale}, {"ramp_pivot", m.ramp_pivot},
      {"stop_count", static_cast<qint64>(m.stops.size())},
      {"freeform_points", static_cast<qint64>(m.freeform_points.size())}};
  QJsonArray stops;
  for (const auto& stop : m.stops) {
    if (stops.size() == static_cast<qsizetype>(kAppearanceDescribedStops)) break;
    QJsonObject described{{"id", text(stop.id.text())}, {"offset", stop.offset}, {"color", value(stop.color)}};
    write_gradient_stop_shape(described, stop);
    stops.append(described);
  }
  result["stops"] = stops;
  if (m.type == FillMaterialType::data_gradient)  // API-041: the fluid channel and the ramp's end values
    result["data"] = QJsonObject{{"channel", text(data_gradient_channel_name(m.data_channel))}, {"low", m.data_low},
                                 {"high", m.data_high}};
  if (m.type == FillMaterialType::noise) {
    QJsonObject noise;
    for (const auto& [name, v] : appearance_noise_fields(m.noise)) noise[text(std::string_view(name).substr(6))] = plain(v);
    result["noise"] = noise;
  }
  const auto source = m.type == FillMaterialType::sdf_gradient ? m.sdf_source
      : m.type == FillMaterialType::pattern ? m.pattern_source
      : m.type == FillMaterialType::curvature ? m.curvature_source
      : m.type == FillMaterialType::thickness ? m.thickness_source : std::nullopt;
  result["source"] = optional_id(source);
  return result;
}
QJsonObject entry_json(const AppearanceEntry& e, std::size_t at) {
  QJsonObject item{{"id", text(e.id.text())}, {"index", static_cast<qint64>(at)},
      {"kind", e.kind == AppearanceEntryKind::fill ? "fill" : "stroke"}, {"enabled", e.enabled}, {"color", value(e.color)},
      {"opacity", e.opacity}, {"blend_mode", text(blend_mode_name(e.blend_mode))}, {"overprint", e.overprint},
      {"part", text(appearance_part_name(e.part))}};
  if (e.kind == AppearanceEntryKind::fill) {
    item["paint"] = paint(e.material);
    return item;
  }
  QJsonArray dashes;
  for (const auto length : stroke_dash_values(e.dash_pattern)) dashes.append(length);
  item["stroke"] = QJsonObject{{"width", e.stroke_width}, {"alignment", mode_name(e.stroke_alignment)},
      {"cap", mode_name(e.stroke_cap)}, {"join", mode_name(e.stroke_join)}, {"miter_limit", e.miter_limit},
      {"fit_endpoints", e.stroke_fit_endpoints}, {"dash_pattern", dashes}, {"dash_offset", e.dash_offset},
      {"pressure_influence", e.stroke_pressure_influence}, {"width_knots", static_cast<qint64>(e.stroke_width_profile.size())}};
  item["path_gradient"] = e.path_length_material.has_value() && e.path_length_material->kind != PathLengthMaterialKind::unknown;
  return item;
}
template <typename Native>
QJsonObject refused(QJsonObject result, const Native& native) {
  result["error"] = QJsonObject{{"code", text(native.refusal->code)}, {"message", text(native.refusal->message)}};
  QJsonArray refused;
  for (const auto& item : native.refused) {
    if (refused.size() == kReceiptRefusals) break;
    QJsonObject entry{{"target", text(item.target)}, {"code", text(item.code)}};
    if (!item.property.empty()) entry["entry"] = text(item.property);
    refused.append(entry);
  }
  result["refused"] = refused;
  result["refused_count"] = static_cast<int>(native.refused.size());
  return result;
}
// Entry values for `set`; unknown names refuse before anything changes.
AppearanceProperties values(const QJsonObject& o) {
  AppearanceProperties p;
  const auto flag = [&](const QString& key) {
    if (!o.value(key).isBool()) throw Error("invalid_request", "Expected a Boolean value");
    return o.value(key).toBool();
  };
  for (auto it = o.begin(); it != o.end(); ++it) {
    const auto key = it.key();
    if (key == "enabled") p.enabled = flag(key);
    else if (key == "overprint") p.overprint = flag(key);
    else if (key == "stroke_fit_endpoints") p.stroke_fit_endpoints = flag(key);
    else if (key == "color") p.color = parse_color(it.value());
    else if (key == "opacity") p.opacity = number(o, key);
    else if (key == "stroke_width") p.stroke_width = number(o, key);
    else if (key == "miter_limit") p.miter_limit = number(o, key);
    else if (key == "dash_offset") p.dash_offset = number(o, key);
    else if (key == "stroke_alignment") p.stroke_alignment = parse_mode<StrokeAlignment>(it.value());
    else if (key == "stroke_cap") p.stroke_cap = parse_mode<StrokeCap>(it.value());
    else if (key == "stroke_join") p.stroke_join = parse_mode<StrokeJoin>(it.value());
    else if (key == "blend_mode") {
      const auto mode = it.value().isString() ? parse_blend_mode(it.value().toString().toStdString()) : std::nullopt;
      if (!mode) throw Error("invalid_request", "Unknown blend mode token");
      p.blend_mode = *mode;
    } else if (key == "dash_pattern") {
      if (!it.value().isArray()) throw Error("invalid_request", "dash_pattern is an array of lengths");
      const auto lengths = it.value().toArray();
      if (lengths.size() > static_cast<qsizetype>(kAppearanceDashValues)) throw Error("limit_exceeded", "At most 32 dash lengths");
      std::vector<double> dashes;
      for (const auto& length : lengths) {
        if (!length.isDouble()) throw Error("invalid_request", "Dash lengths are numbers");
        dashes.push_back(length.toDouble());
      }
      p.dash_pattern = std::move(dashes);
    } else {
      throw Error("unknown_property", "Not an appearance entry value");
    }
  }
  return p;
}
AppearanceFieldValue field_value(const QJsonValue& v) {
  if (v.isBool()) return v.toBool();
  if (v.isDouble() && std::isfinite(v.toDouble())) return v.toDouble();
  if (v.isString() && v.toString().size() <= 64) return v.toString().toStdString();
  if (v.isArray() && v.toArray().size() <= 6) {
    std::vector<double> numbers;
    for (const auto& n : v.toArray()) {
      if (!n.isDouble() || !std::isfinite(n.toDouble())) throw Error("invalid_request", "Material arrays hold finite numbers");
      numbers.push_back(n.toDouble());
    }
    return numbers;
  }
  throw Error("invalid_request", "Material values are numbers, Booleans, tokens or six numbers");
}
}  // namespace

QJsonObject describe_appearance(EditorServices& editor, const QJsonObject& params) {
  if (!params.value("targets").isArray()) throw Error("invalid_request", "targets is an array of IDs");
  const auto list = params.value("targets").toArray();
  if (list.size() > static_cast<qsizetype>(kAppearanceTargets)) throw Error("limit_exceeded", "Name 1 to 16 targets");
  std::vector<std::string> targets;
  for (const auto& item : list) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 128)
      throw Error("invalid_request", "Every target is a bounded nonempty string");
    targets.push_back(item.toString().toStdString());
  }
  const auto native = editor.automation.describe_appearance(targets);
  QJsonObject result{{"state", state(native.state)}, {"consistency", "authored_base_values"}, {"order", "bottom_to_top"}};
  if (native.refusal) return refused(result, native);
  const auto& document = editor.session.document();
  QJsonArray described;
  for (const auto& t : native.targets) {
    QJsonArray entries, tracks;
    for (std::size_t i = 0; i < t.entries.size(); ++i) entries.append(entry_json(t.entries[i], i));
    for (const auto& k : t.tracks)
      tracks.append(QJsonObject{{"property", text(k.property)}, {"enabled", k.enabled}, {"keys", static_cast<qint64>(k.keys)}});
    QJsonObject item{{"id", text(t.id.text())}, {"name", text(document.name_of(t.id))}, {"entries", entries},
        {"entry_count", static_cast<qint64>(t.entry_count)}, {"style_tags", static_cast<qint64>(t.style_tags)},
        {"tracks", tracks}, {"track_count", static_cast<qint64>(t.track_count)}};
    if (!t.node.empty()) item["node"] = text(t.node.text());
    described.append(item);
  }
  result["targets"] = described;
  return result;
}

namespace {
// Data Gradient Auto Range (API-041): the fill panel's button. Min and Max from the channel's values (2nd-98th
// percentile) in the first published item painted by the one named fill that carries Data Gradient channels.
void data_auto_range(EditorServices& editor, AppearanceEditRequest& request) {
  const auto found = std::ranges::find(request.fields, std::string("data_auto_range"), &AppearanceField::first);
  if (found == request.fields.end()) return;
  const auto* on = std::get_if<bool>(&found->second);
  if (!on || !*on) throw Error("invalid_request", "data_auto_range is true");
  request.fields.erase(found);
  if (request.entries.size() != 1) throw Error("invalid_request", "data_auto_range fits one fill entry");
  for (const auto& field : request.fields)
    if (field.first == "data_low" || field.first == "data_high")
      throw Error("invalid_request", "data_auto_range replaces data_low and data_high");
  const auto& ref = request.entries.front();
  const auto& document = editor.session.document();
  const AppearanceEntry* entry{};
  for (const auto& id : document.visible_order())
    if (id.text() == ref.target)
      if (const auto* entries = document.appearance.appearance_entries({AppearanceOwnerKind::base, id}))
        for (const auto& candidate : *entries)
          if (candidate.id.text() == ref.entry) entry = &candidate;
  if (!entry) return;  // the native edit refuses the unknown target or entry
  auto channel = entry->material.data_channel;
  for (const auto& field : request.fields)
    if (const auto* token = std::get_if<std::string>(&field.second); token && field.first == "data_channel")
      if (const auto parsed = parse_data_gradient_channel(*token)) channel = *parsed;
  for (const auto& item : editor.frame.scene().items) {
    if (!item.data_field || !item.data_field->grid ||
        std::ranges::none_of(item.appearance_program, [&](const auto& e) { return e.entry == entry->id; }))
      continue;
    if (const auto range = data_gradient_auto_range(*item.data_field->grid, channel)) {
      request.fields.emplace_back("data_low", range->first);
      request.fields.emplace_back("data_high", range->second);
      return;
    }
  }
  throw Error("not_available", "No Data Gradient values for this fill at the current frame (enable fluid.record_data "
                               "on its FLIP Fluid/Granular tag and let the simulation reach the playhead)");
}
}  // namespace

bool appearance_method(const QString& method) { return method == "appearance_edit"; }
Color protocol_color(const QJsonValue& input) { return parse_color(input); }

QJsonObject appearance_mutation(const QJsonObject& params, EditorServices& editor) {
  AppearanceEditRequest request;
  const auto kind = string(params, "kind");
  request.kind = static_cast<AppearanceEditKind>(token(params, "kind", kKinds));
  switch (request.kind) {
    case AppearanceEditKind::add:
    case AppearanceEditKind::duplicate:
    case AppearanceEditKind::remove:
    case AppearanceEditKind::move:
      request.target = id(params, "target");
      if (request.kind == AppearanceEditKind::add) {
        request.entry_kind = static_cast<AppearanceEntryKind>(token(params, "entry_kind", kEntryKinds));
        if (present(params, "part")) request.part = static_cast<AppearancePart>(token(params, "part", kEntryParts));
      } else {
        request.entry = id(params, "entry");
      }
      if (present(params, "index")) request.index = index(params, "index");
      break;
    default: {
      if (!params.value("entries").isArray()) throw Error("invalid_request", "entries is an array of {target, entry}");
      const auto entries = params.value("entries").toArray();
      if (entries.size() > static_cast<qsizetype>(kAppearanceEntries)) throw Error("limit_exceeded", "Name 1 to 32 entries");
      for (const auto& item : entries) {
        if (!item.isObject()) throw Error("invalid_request", "entries is an array of {target, entry}");
        const auto ref = item.toObject();
        request.entries.push_back({id(ref, "target"), id(ref, "entry"), present(ref, "stop") ? id(ref, "stop") : std::string{}});
      }
      if (request.kind == AppearanceEditKind::set) {
        request.properties = values(object(params, "values"));
      } else if (request.kind == AppearanceEditKind::paint) {
        const auto type = string(params, "type", 32).toStdString();
        request.type = parse_fill_material_type(type);
        if (request.type == FillMaterialType::unknown || fill_material_type_name(request.type) != type)
          throw Error("invalid_request", "Unknown material type");
      } else if (request.kind == AppearanceEditKind::material) {
        const auto fields = object(params, "fields");
        if (fields.size() > static_cast<qsizetype>(kAppearanceMaterialEdits)) throw Error("limit_exceeded", "At most 48 material fields");
        for (auto it = fields.begin(); it != fields.end(); ++it)
          request.fields.emplace_back(it.key().toStdString(), field_value(it.value()));
        data_auto_range(editor, request);
      } else if (request.kind == AppearanceEditKind::gradient) {
        if (!params.value("stops").isArray())
          throw Error("invalid_request", "stops is an array of {offset, color, interpolation?, midpoint?}");
        const auto stops = params.value("stops").toArray();
        if (stops.size() > static_cast<qsizetype>(kAppearanceStops)) throw Error("limit_exceeded", "At most 256 stops");
        for (const auto& item : stops) {
          if (!item.isObject()) throw Error("invalid_request", "stops is an array of {offset, color, interpolation?, midpoint?}");
          const auto stop = item.toObject();
          GradientStop value{{}, number(stop, "offset"), parse_color(stop.value("color"))};
          read_gradient_stop_shape(stop, value);
          request.stops.push_back(std::move(value));
        }
      } else if (request.kind == AppearanceEditKind::source) {
        if (!params.contains("source")) throw Error("invalid_request", "source is an object ID or null");
        if (present(params, "source")) request.source = id(params, "source");
      } else {
        request.component = static_cast<ColorAnimationComponent>(token(params, "component", kComponents));
        request.value = number(params, "value");
      }
    }
  }
  const auto native = editor.automation.edit_appearance(state(object(params, "expected"), editor.automation.state()), request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return refused(result, native);
  QJsonArray created;
  for (const auto& entry : native.created) created.append(text(entry.text()));
  result["status"] = "committed"; result["committed"] = true;
  result["kind"] = kind;
  result["created"] = created;
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}
}  // namespace vecto_desktop::automation
