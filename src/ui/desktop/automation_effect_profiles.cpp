#include "automation_effect_profiles.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/appearance.hpp"
#include "vecto/core/automation_effect_profiles.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"

#include <algorithm>
#include <string>

namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
bool present(const QJsonObject& o, const QString& key) { return o.contains(key) && !o.value(key).isNull(); }
std::optional<double> optional_number(const QJsonObject& o, const QString& key) {
  if (!present(o, key)) return std::nullopt;
  return number(o, key);
}
std::optional<Point> optional_point(const QJsonObject& o, const QString& key) {
  if (!present(o, key)) return std::nullopt;
  if (!o.value(key).isObject()) throw Error("invalid_request", "Curve handles are {x, y} objects");
  const auto value = o.value(key).toObject();
  return Point{number(value, "x"), number(value, "y")};
}
std::optional<bool> optional_bool(const QJsonObject& o, const QString& key) {
  if (!present(o, key)) return std::nullopt;
  if (!o.value(key).isBool()) throw Error("invalid_request", "Expected a Boolean value");
  return o.value(key).toBool();
}
QJsonObject point(Point value) { return {{"x", value.x}, {"y", value.y}}; }

// The curve's points with the fields keyed on each point's track.
QJsonArray points(const std::vector<SplineProfilePoint>& values, const std::vector<std::string>* keyed,
                  const std::string& prefix) {
  QJsonArray result;
  for (const auto& value : values) {
    QJsonObject item{{"id", text(value.id.text())}, {"position", value.position}, {"value", value.value},
        {"in_handle", point(value.in_handle)}, {"out_handle", point(value.out_handle)},
        {"linked", value.tangents_linked}};
    if (keyed) {
      QJsonArray animated;
      const auto start = prefix + std::string(value.id.text()) + ".";
      for (const auto& field : *keyed)
        if (field.starts_with(start)) animated.append(text(std::string_view(field).substr(start.size())));
      item["animated"] = animated;
    }
    result.append(item);
  }
  return result;
}
}  // namespace

QJsonArray effect_profile_catalog(EffectType type) {
  QJsonArray result;
  for (const auto& curve : effect_profile_curves()) {
    if (curve.type != type) continue;
    result.append(QJsonObject{{"curve", text(curve.name)}, {"label", text(curve.label)},
        {"minimum", curve.minimum}, {"maximum", curve.maximum}, {"replace_values", curve.replaceable}});
  }
  return result;
}

std::vector<DeformerRemapPoint> effect_profile_request(const QJsonObject& params) {
  if (!params.value("points").isArray()) throw Error("invalid_request", "points is an array of curve points");
  const auto list = params.value("points").toArray();
  if (list.size() > static_cast<qsizetype>(kEffectProfilePoints)) throw Error("limit_exceeded", "A curve has 2 to 64 points");
  std::vector<DeformerRemapPoint> result;
  for (const auto& item : list) {
    if (!item.isObject()) throw Error("invalid_request", "A curve point is {id?, position?, value?, in_handle?, out_handle?, linked?}");
    const auto value = item.toObject();
    DeformerRemapPoint request;
    if (present(value, "id")) request.id = string(value, "id").toStdString();
    request.position = optional_number(value, "position");
    request.value = optional_number(value, "value");
    request.in_handle = optional_point(value, "in_handle");
    request.out_handle = optional_point(value, "out_handle");
    request.linked = optional_bool(value, "linked");
    result.push_back(std::move(request));
  }
  return result;
}

QJsonObject describe_effect_profiles(EditorServices& editor, const QJsonObject& params) {
  const auto ref = object(params, "effect");
  const auto style = string(ref, "style").toStdString();
  const auto effect = string(ref, "effect").toStdString();
  const auto only = present(params, "curve") ? string(params, "curve", 64).toStdString() : std::string{};
  const auto& document = editor.session.document();
  QJsonObject result{{"state", state(editor.automation.state())}, {"consistency", "authored_base_values"}};
  const auto fail = [&](const char* code, const std::string& message) {
    result["error"] = QJsonObject{{"code", code}, {"message", text(message)}};
    return result;
  };
  const StyleDefinitionIntent* definition = nullptr;
  for (const auto& tag : document.appearance.style_tags())
    if (tag.id.text() == style) definition = document.appearance.find_style_definition(tag.definition);
  if (!definition)
    for (const auto& candidate : document.appearance.style_definitions())
      if (candidate.id.text() == style) definition = &candidate;
  if (!definition) return fail("unknown_style", "No Style tag or definition " + style);
  const auto entry = std::ranges::find_if(definition->effects, [&](const EffectEntry& e) { return e.id.text() == effect; });
  if (entry == definition->effects.end()) return fail("unknown_effect", "The Style has no FX " + effect);
  // The current frame's curve: what the inspector's curve editor shows and an edit starts from.
  const EffectEntry* shown = &*entry;
  if (const auto* frame = editor.session.evaluated_document().appearance.find_style_definition(definition->id)) {
    const auto found = std::ranges::find(frame->effects, entry->id, &EffectEntry::id);
    if (found != frame->effects.end() && found->type == entry->type) shown = &*found;
  }
  // The definition's tracks on this FX, as fields after "effect.<id>.".
  std::vector<std::string> keyed;
  const auto owner = "effect." + std::string(entry->id.text()) + ".";
  for (const auto& track : document.container_animation_tracks())
    if (track.owner == definition->id && track.property.starts_with(owner))
      keyed.push_back(track.property.substr(owner.size()));
  QJsonArray curves;
  for (const auto& curve : effect_profile_curves()) {
    if (curve.type != entry->type || (!only.empty() && curve.name != only)) continue;
    const auto* base = effect_profile_points(*entry, curve);
    const auto* frame = effect_profile_points(*shown, curve);
    const std::string prefix(curve.address);
    curves.append(QJsonObject{{"curve", text(curve.name)}, {"label", text(curve.label)},
        {"minimum", curve.minimum}, {"maximum", curve.maximum}, {"replace_values", curve.replaceable},
        // Erode / Dilate reads an empty Falloff Profile as its linear default.
        {"uses_default", base->empty()},
        {"points", points(*base, &keyed, prefix)}, {"displayed_points", points(*frame, nullptr, prefix)},
        {"animated", std::ranges::any_of(keyed, [&](const std::string& f) { return f.starts_with(prefix); })}});
  }
  if (!only.empty() && curves.isEmpty()) return fail("unknown_curve", "The FX has no curve " + only);
  result["effect"] = QJsonObject{{"style", text(style)}, {"effect", text(effect)},
      {"kind", text(effect_type_name(entry->type))}};
  result["profiles"] = curves;
  return result;
}
}  // namespace vecto_desktop::automation
