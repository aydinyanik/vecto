#include "automation_effects.hpp"
#include "automation_appearance.hpp"
#include "automation_effect_profiles.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_effects.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "../../renderer/reaction_diffusion_live.hpp"
#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonArray>
#include <array>
#include <chrono>
#include <cmath>
#include <future>

namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
constexpr int kReceiptRefusals = 48;  // receipts stay within the 16 KiB retention reservation
constexpr std::array kStyleKinds{"add", "link", "copy", "move", "unique", "remove", "enable"};
constexpr std::array kEffectKinds{"add", "duplicate", "remove", "move", "enable", "set", "focus_blur_focus_at",
                                "focus_blur_aperture_preset", "remove_many", "move_to",
                                "reaction_diffusion_freeze", "reaction_diffusion_unfreeze",
                                "lenia_freeze", "lenia_unfreeze", "set_profile"};
constexpr std::array kParameterTypes{"number", "integer", "boolean", "token", "color", "reference", "text", "reference_list"};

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
bool flag(const QJsonObject& o, const QString& key) {
  if (!o.value(key).isBool()) throw Error("invalid_request", "Expected a Boolean value");
  return o.value(key).toBool();
}
std::string id(const QJsonObject& o, const QString& key) { return string(o, key).toStdString(); }
QJsonValue optional_id(const std::optional<Uuid>& value) { return value ? QJsonValue(text(value->text())) : QJsonValue(); }
QJsonValue plain(const AnimationValue& v) {
  if (const auto* n = std::get_if<double>(&v)) return *n;
  if (const auto* i = std::get_if<std::int64_t>(&v)) return static_cast<qint64>(*i);
  if (const auto* b = std::get_if<bool>(&v)) return *b;
  if (const auto* s = std::get_if<std::string>(&v)) return text(*s);
  return value(v);  // colour object
}
AnimationValue parameter_value(const QJsonValue& v) {
  if (v.isBool()) return v.toBool();
  if (v.isDouble() && std::isfinite(v.toDouble())) return v.toDouble();
  // Mode tokens and IDs are short; Halftone characters and font names are text up to 512 bytes.
  if (v.isString() && v.toString().size() <= 512) return v.toString().toStdString();
  if (v.isObject()) return protocol_color(v);
  throw Error("invalid_request", "FX parameter values are numbers, Booleans, text, mode tokens or colour objects");
}
// An object ID list parameter (the Halftone Shape Set): a JSON array of IDs, joined by commas natively.
AnimationValue id_list_value(const QJsonValue& v) {
  if (!v.isArray() || v.toArray().size() > 64) throw Error("invalid_request", "Give an array of at most 64 object IDs");
  std::string ids;
  for (const auto& item : v.toArray()) {
    if (!item.isString() || !is_uuid_v7(item.toString().toStdString()))
      throw Error("invalid_request", "Give an array of at most 64 object IDs");
    if (!ids.empty()) ids += ',';
    ids += item.toString().toStdString();
  }
  return ids;
}
QJsonValue id_list_json(const AnimationValue& v) {
  QJsonArray ids;
  if (const auto* list = std::get_if<std::string>(&v))
    for (const auto& id : QString::fromStdString(*list).split(',', Qt::SkipEmptyParts)) ids.append(id);
  return ids;
}
EffectRef effect_ref(const QJsonValue& item) {
  if (!item.isObject()) throw Error("invalid_request", "An FX reference is {style, effect}");
  const auto o = item.toObject();
  return {id(o, "style"), id(o, "effect")};
}
template <typename Native>
QJsonObject refused(QJsonObject result, const Native& native) {
  result["error"] = QJsonObject{{"code", text(native.refusal->code)}, {"message", text(native.refusal->message)}};
  QJsonArray refused;
  for (const auto& item : native.refused) {
    if (refused.size() == kReceiptRefusals) break;
    QJsonObject entry{{"target", text(item.target)}, {"code", text(item.code)}};
    if (!item.property.empty()) entry["parameter"] = text(item.property);
    refused.append(entry);
  }
  result["refused"] = refused;
  result["refused_count"] = static_cast<int>(native.refused.size());
  return result;
}
QJsonArray ids(const std::vector<Uuid>& values) {
  QJsonArray result;
  for (const auto& value : values) result.append(text(value.text()));
  return result;
}
}  // namespace

QJsonObject effect_catalog(const QJsonObject& params) {
  std::vector<EffectType> detailed;
  if (present(params, "kinds")) {
    if (!params.value("kinds").isArray()) throw Error("invalid_request", "kinds is an array of FX kind tokens");
    const auto kinds = params.value("kinds").toArray();
    if (kinds.size() > static_cast<qsizetype>(kEffectCatalogKinds)) throw Error("limit_exceeded", "Name at most 16 kinds");
    for (const auto& kind : kinds) {
      const auto name = kind.toString().toStdString();
      const auto type = parse_effect_type(name);
      if (type == EffectType::unknown || effect_type_name(type) != name) throw Error("unknown_kind", "Unknown FX kind");
      detailed.push_back(type);
    }
  }
  QJsonArray kinds;
  for (const auto& kind : vecto::core::effect_catalog()) {
    QJsonObject item{{"kind", text(effect_type_name(kind.type))}, {"name", text(effect_type_display_name(kind.type))},
        {"category", text(effect_category_name(effect_category(kind.type)))}, {"container", kind.container},
        {"addable", kind.addable}, {"parameter_count", static_cast<qint64>(kind.parameters.size())}};
    if (const auto profiles = effect_profile_catalog(kind.type); !profiles.isEmpty()) item["profiles"] = profiles;
    if (std::ranges::find(detailed, kind.type) != detailed.end()) {
      QJsonArray parameters;
      for (const auto& p : kind.parameters) {
        QJsonObject parameter{{"field", text(p.field)}, {"type", kParameterTypes[static_cast<std::size_t>(p.type)]}, {"animatable", p.animatable}};
        if (p.range) { parameter["minimum"] = p.range->first; parameter["maximum"] = p.range->second; }
        if (!p.choices.empty()) {
          QJsonArray choices;
          for (const auto& c : p.choices) choices.append(text(c));
          parameter["choices"] = choices;
        }
        parameters.append(parameter);
      }
      item["parameters"] = parameters;
    }
    kinds.append(item);
  }
  return {{"kinds", kinds}, {"units", "authored intent units (fractions, not percent)"}};
}

QJsonObject describe_styles(EditorServices& editor, const QJsonObject& params, bool effects) {
  if (!params.value("targets").isArray()) throw Error("invalid_request", "targets is an array of IDs");
  const auto list = params.value("targets").toArray();
  if (list.size() > static_cast<qsizetype>(kEffectTargets)) throw Error("limit_exceeded", "Name 1 to 16 targets");
  std::vector<std::string> targets;
  for (const auto& item : list) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 128)
      throw Error("invalid_request", "Every target is a bounded nonempty string");
    targets.push_back(item.toString().toStdString());
  }
  const auto native = editor.automation.describe_styles(targets, effects);
  QJsonObject result{{"state", state(native.state)}, {"consistency", "authored_base_values"},
                     {"order", effects ? "styles_left_to_right_fx_top_to_bottom" : "left_to_right"}};
  if (native.refusal) return refused(result, native);
  const auto& document = editor.session.document();
  QJsonArray described;
  for (const auto& t : native.targets) {
    QJsonArray tags;
    for (const auto& s : t.tags) {
      QJsonObject tag{{"id", text(s.id.text())}, {"definition", text(s.definition.text())}, {"name", text(s.name)},
          {"enabled", s.enabled}, {"owners", static_cast<qint64>(s.owners)}, {"shared", s.owners > 1},
          {"entry_count", static_cast<qint64>(s.entry_count)}, {"effect_count", static_cast<qint64>(s.effect_count)}};
      if (effects) {
        QJsonArray fx;
        for (const auto& e : s.effects) {
          QJsonObject parameters;
          QJsonArray animated;
          for (const auto& p : e.parameters) {
            parameters[text(p.field)] = p.field == kEffectHalftoneShapesField ? id_list_json(p.value) : plain(p.value);
            if (p.animated) animated.append(text(p.field));
          }
          fx.append(QJsonObject{{"id", text(e.id.text())}, {"index", static_cast<qint64>(e.index)},
              {"kind", text(effect_type_name(e.type))}, {"name", text(effect_type_display_name(e.type))},
              {"enabled", e.enabled}, {"group", optional_id(e.group)}, {"parameters", parameters}, {"animated", animated}});
        }
        tag["effects"] = fx;
      }
      tags.append(tag);
    }
    described.append(QJsonObject{{"id", text(t.id.text())}, {"name", text(document.name_of(t.id))},
        {"style_tags", tags}, {"tag_count", static_cast<qint64>(t.tag_count)}});
  }
  result["targets"] = described;
  if (effects) result["effects_truncated"] = native.effects_truncated;
  return result;
}

bool effect_method(const QString& method) { return method == "style_edit" || method == "effect_edit"; }

QJsonObject effect_mutation(const QString& method, const QJsonObject& params, EditorServices& editor) {
  EffectEditRequest request;
  const auto kind = string(params, "kind");
  if (method == "style_edit") {
    request.kind = static_cast<EffectEditKind>(token(params, "kind", kStyleKinds));
    if (request.kind != EffectEditKind::style_add) request.tag = id(params, "tag");
    if (request.kind <= EffectEditKind::style_move) {
      request.target = id(params, "target");
      if (present(params, "index")) request.index = index(params, "index");
    }
    if (request.kind == EffectEditKind::style_enable) request.enabled = flag(params, "enabled");
  } else {
    request.kind = static_cast<EffectEditKind>(static_cast<std::size_t>(EffectEditKind::add) + token(params, "kind", kEffectKinds));
    if (request.kind == EffectEditKind::add) {
      request.target = id(params, "target");
      const auto name = string(params, "effect_kind", 64).toStdString();
      request.type = parse_effect_type(name);
      if (effect_type_name(request.type) != name) request.type = EffectType::unknown;
      if (present(params, "index")) request.index = index(params, "index");
    } else if (request.kind == EffectEditKind::remove_many || request.kind == EffectEditKind::move_to) {
      if (!params.value("effects").isArray()) throw Error("invalid_request", "effects is an array of {style, effect}");
      const auto effects = params.value("effects").toArray();
      if (effects.size() > static_cast<qsizetype>(kEffectReferences)) throw Error("limit_exceeded", "Name 1 to 32 FX");
      for (const auto& item : effects) request.effects.push_back(effect_ref(item));
      if (request.kind == EffectEditKind::move_to) {
        request.target = id(params, "target");
        if (present(params, "anchor")) {
          request.anchor = id(params, "anchor");
          const auto position = present(params, "position") ? string(params, "position", 16) : QStringLiteral("after");
          if (position != "before" && position != "after" && position != "inside")
            throw Error("invalid_request", "position is before, after or inside");
          request.after = position == "after";
          request.inside = position == "inside";
        }
      }
    } else if (request.kind == EffectEditKind::set) {
      if (!params.value("effects").isArray()) throw Error("invalid_request", "effects is an array of {style, effect}");
      const auto effects = params.value("effects").toArray();
      if (effects.size() > static_cast<qsizetype>(kEffectReferences)) throw Error("limit_exceeded", "Name 1 to 32 FX");
      for (const auto& item : effects) request.effects.push_back(effect_ref(item));
      const auto values = object(params, "parameters");
      if (values.size() > static_cast<qsizetype>(kEffectParameterEdits)) throw Error("limit_exceeded", "At most 48 FX parameters");
      for (auto it = values.begin(); it != values.end(); ++it) {
        if (it.key().size() > 128) throw Error("invalid_request", "FX parameter names are bounded");
        // Source fields: an object ID, null (None) or an FX branch output {owner, definition, group}.
        if (it.value().isObject() && it.value().toObject().contains("group")) {
          if (request.branch_source) throw Error("invalid_request", "Name at most one FX branch output per edit");
          const auto branch = it.value().toObject();
          const auto owner = id(branch,"owner"), definition = id(branch,"definition"), group = id(branch,"group");
          if (!is_uuid_v7(owner) || !is_uuid_v7(definition) || !is_uuid_v7(group)) throw Error("invalid_request","FX branch IDs must be UUIDs");
          request.branch_source = std::pair{it.key().toStdString(), FxBranchSource{{},Uuid{owner},Uuid{definition},Uuid{group}}};
          request.parameters.emplace_back(it.key().toStdString(),std::string{});
        } else if (it.value().isNull()) {
          request.parameters.emplace_back(it.key().toStdString(),std::string{});
        } else if (it.key().toStdString() == kEffectHalftoneShapesField) {
          request.parameters.emplace_back(it.key().toStdString(), id_list_value(it.value()));
        } else request.parameters.emplace_back(it.key().toStdString(), parameter_value(it.value()));
      }
      if (present(params, "ramp")) {
        if (!params.value("ramp").isArray()) throw Error("invalid_request", "ramp is an array of {offset, color}");
        for (const auto& item : params.value("ramp").toArray()) {
          if (!item.isObject()) throw Error("invalid_request", "ramp is an array of {offset, color}");
          const auto stop = item.toObject();
          GradientStop value{{}, number(stop, "offset"), protocol_color(stop.value("color"))};
          read_gradient_stop_shape(stop, value);
          request.ramp.push_back(std::move(value));
        }
      }
    } else {
      request.effect = effect_ref(params.value("effect"));
      if (present(params, "index")) request.index = index(params, "index");
      if (request.kind == EffectEditKind::enable) request.enabled = flag(params, "enabled");
      if (request.kind == EffectEditKind::focus_blur_focus_at) {
        // Depth of Field pipette: {"point": [x, y]} in document coordinates.
        const auto point = params.value("point").toArray();
        if (point.size() != 2 || !point[0].isDouble() || !point[1].isDouble())
          throw Error("invalid_request", "point is [x, y] in document coordinates");
        request.point = std::pair{point[0].toDouble(), point[1].toDouble()};
      }
      if (request.kind == EffectEditKind::focus_blur_aperture_preset) {
        request.preset = params.value("preset").toString().toStdString();
      }
      if (request.kind == EffectEditKind::set_profile) {
        request.profile = string(params, "curve", 64).toStdString();
        request.profile_points = effect_profile_request(params);
        if (present(params, "replace_values")) request.replace_values = flag(params, "replace_values");
      }
      if (request.kind == EffectEditKind::reaction_diffusion_freeze || request.kind == EffectEditKind::lenia_freeze) {
        // The running Live simulation lives on the canvas GPU context: the next canvas
        // draw reads it back once. Keep events flowing so that draw can happen.
        const auto capture = vecto::renderer::capture_reaction_diffusion(Uuid{request.effect.effect});
        QElapsedTimer waited;
        waited.start();
        while (capture.wait_for(std::chrono::seconds(0)) != std::future_status::ready && waited.elapsed() < 3000) {
          QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
        if (capture.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
          throw Error("not_running", request.kind == EffectEditKind::lenia_freeze
              ? "The Live Lenia is not running on the canvas"
              : "The Live Reaction Diffusion is not running on the canvas");
        request.frozen = capture.get();
      }
    }
  }
  const auto native = editor.automation.edit_effects(state(object(params, "expected"), editor.automation.state()), request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return refused(result, native);
  result["status"] = "committed"; result["committed"] = true;
  result["kind"] = kind;
  result["created"] = ids(native.created);
  if (request.kind == EffectEditKind::add) result["created_styles"] = ids(native.created_styles);
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}
}  // namespace vecto_desktop::automation
