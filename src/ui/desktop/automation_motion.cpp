#include "automation_motion.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_motion.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/motion_bake.hpp"
#include "vecto/core/session_commands.hpp"
#include "../windows/curve_presets.hpp"
#include "../windows/motion_preset_catalog.hpp"
#include <QtCore/QJsonArray>
#include <algorithm>
#include <array>
#include <cmath>

// API-023 (docs/slices/API-023-motion.md): motion families, curve presets, key motion profiles and MotionCommands
// edits on explicit keys.
namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
constexpr int kReceiptRefusals = 48;  // receipts stay within the 16 KiB retention reservation
constexpr std::array kKinds{"apply", "curve_preset", "profiles", "clear_dormant", "position_offset", "bake"};
constexpr std::array kSides{"incoming", "outgoing", "both", "selected_intervals"};
constexpr std::size_t kFamilies = 24, kDirections = 4;

bool present(const QJsonObject& o, const QString& key) { return o.contains(key) && !o.value(key).isNull(); }
template <std::size_t N>
std::size_t token(const QJsonObject& o, const QString& key, const std::array<const char*, N>& tokens) {
  const auto value = string(o, key);
  for (std::size_t i = 0; i < N; ++i) if (value == tokens[i]) return i;
  throw Error("invalid_request", "Unknown enumeration token");
}
bool flag(const QJsonObject& o, const QString& key) {
  if (!o.value(key).isBool()) throw Error("invalid_request", "Expected a Boolean value");
  return o.value(key).toBool();
}
std::optional<double> optional_number(const QJsonObject& o, const QString& key) {
  if (!present(o, key)) return std::nullopt;
  return number(o, key);
}
QJsonArray array(const QJsonObject& o, const QString& key, std::size_t limit) {
  if (!o.value(key).isArray()) throw Error("invalid_request", "Expected an array");
  const auto items = o.value(key).toArray();
  if (static_cast<std::size_t>(items.size()) > limit)
    throw Error("limit_exceeded", QStringLiteral("%1 holds %2 items; the limit is %3 per call, so send smaller batches")
        .arg(key).arg(items.size()).arg(limit).toUtf8().constData());
  return items;
}
TimelineKeyRef key_ref(const QJsonObject& ref) {
  TimelineKeyRef key{string(ref, "track").toStdString(), {}, std::nullopt};
  if (present(ref, "key") == present(ref, "frame")) throw Error("invalid_request", "Name a key ID or a frame");
  if (present(ref, "key")) key.key = string(ref, "key").toStdString();
  else key.frame = number(ref, "frame");
  return key;
}
std::vector<TimelineKeyRef> key_refs(const QJsonObject& o) {
  std::vector<TimelineKeyRef> result;
  for (const auto& item : array(o, "keys", kMotionKeyRefs)) {
    if (!item.isObject()) throw Error("invalid_request", "A key reference is {track, key} or {track, frame}");
    result.push_back(key_ref(item.toObject()));
  }
  return result;
}
MotionProcedureSpec procedure_spec(const QJsonValue& v) {
  if (!v.isObject()) throw Error("invalid_request", "A procedure is an object or null");
  const auto o = v.toObject();
  MotionProcedureSpec spec;
  if (present(o, "family")) {
    spec.family = parse_motion_family(string(o, "family", 32).toStdString());
    if (!spec.family) throw Error("invalid_request", "Unknown motion family (see the motion catalog)");
  }
  if (present(o, "direction")) {
    spec.direction = parse_motion_direction(string(o, "direction", 16).toStdString());
    if (!spec.direction) throw Error("invalid_request", "Direction is in, out, in_out or out_in");
  }
  spec.departure = optional_number(o, "departure_reach");
  spec.arrival = optional_number(o, "arrival_reach");
  spec.amount = optional_number(o, "amount");
  spec.oscillations = optional_number(o, "oscillations");
  spec.peak_time = optional_number(o, "peak_time");
  spec.tail = optional_number(o, "tail");
  if (present(o, "return_crossing")) spec.return_crossing = flag(o, "return_crossing");
  return spec;
}
QJsonValue procedure(const std::optional<AnimationProcedure>& p) {
  if (!p) return QJsonValue();
  return QJsonObject{{"family", text(motion_family_name(p->family))}, {"direction", text(motion_direction_name(p->direction))},
      {"departure_reach", p->departure}, {"arrival_reach", p->arrival}, {"amount", p->amount},
      {"oscillations", p->oscillations}, {"return_crossing", p->return_crossing}, {"peak_time", p->peak_time},
      {"tail", p->tail}};
}
QString preset_id(const char* label) {
  auto id = QString::fromLatin1(label).toLower();
  id.replace(QLatin1Char(' '), QLatin1Char('_')).replace(QLatin1Char('-'), QLatin1Char('_'));
  return id;
}
QJsonValue plain(const AnimationValue& v) {
  if (const auto* n = std::get_if<double>(&v)) return *n;
  return QJsonValue();
}
QJsonObject parameter(double minimum, double maximum, double fallback, const char* meaning) {
  return {{"minimum", minimum}, {"maximum", maximum}, {"default", fallback}, {"meaning", meaning}};
}
}  // namespace

QJsonObject motion_catalog() {
  const AnimationProcedure defaults;
  QJsonArray families;
  for (std::size_t i = 0; i < kFamilies; ++i) {
    const auto family = static_cast<MotionFamily>(i);
    const auto group = std::ranges::find(vecto::ui::windows::motionEasingFamilies, family) !=
        vecto::ui::windows::motionEasingFamilies.end() ? "easing"
        : std::ranges::find(vecto::ui::windows::motionCharacterFamilies, family) !=
        vecto::ui::windows::motionCharacterFamilies.end() ? "character" : "basic";
    QJsonObject variants;
    for (std::size_t d = 0; d < kDirections; ++d) {
      AnimationProcedure p{family, static_cast<MotionDirection>(d)};
      variants[text(motion_direction_name(p.direction))] = vecto::ui::windows::motionVariantLabel(p);
    }
    families.append(QJsonObject{{"id", text(motion_family_name(family))},
        {"label", vecto::ui::windows::motionPresetLabel(family)}, {"group", group}, {"variants", variants}});
  }
  QJsonArray directions, sides, presets;
  for (std::size_t d = 0; d < kDirections; ++d) directions.append(text(motion_direction_name(static_cast<MotionDirection>(d))));
  for (const auto* side : kSides) sides.append(side);
  for (const auto& preset : vecto::ui::windows::curve_presets())
    presets.append(QJsonObject{{"id", preset_id(preset.label)}, {"label", preset.label}, {"procedure", procedure(preset.procedure)}});
  return {{"families", families}, {"directions", directions}, {"sides", sides}, {"curve_presets", presets},
      {"parameters", QJsonObject{
          {"departure_reach", parameter(0.01, 0.97, defaults.departure, "normalized Bezier departure reach (sum with arrival_reach <= 0.98)")},
          {"arrival_reach", parameter(0.01, 0.97, defaults.arrival, "normalized Bezier arrival reach")},
          {"amount", parameter(0, 3, defaults.amount, "character strength")},
          {"oscillations", parameter(1, 8, defaults.oscillations, "oscillation count")},
          {"peak_time", parameter(0.1, 0.9, defaults.peak_time, "Elastic Out return-crossing peak, fraction of A-B")},
          {"tail", parameter(0, 10, defaults.tail, "settling tail after B, multiples of A-B")}}},
      {"return_crossing_default", defaults.return_crossing},
      {"connection", QJsonObject{{"minimum", 0.05}, {"maximum", 0.95}, {"gap", kMotionConnectionGap},
          {"left", AnimationMotionConnection{}.left}, {"right", AnimationMotionConnection{}.right}}},
      {"bake", QJsonObject{{"tolerance_minimum", kMotionBakeMinRelativeTolerance},
          {"tolerance_maximum", kMotionBakeMaxRelativeTolerance}, {"tolerance_default", kMotionBakeRelativeTolerance},
          {"frames", static_cast<qint64>(kMotionBakeFrameLimit)}, {"keys", static_cast<qint64>(kMotionBakeKeyLimit)},
          {"samples", static_cast<qint64>(kMotionBakeSampleLimit)}}}};
}

QJsonObject describe_motion(EditorServices& editor, const QJsonObject& params) {
  std::vector<std::string> targets;
  for (const auto& item : array(params, "targets", kTimelineTargets)) {
    if (!item.isString()) throw Error("invalid_request", "targets is an array of IDs");
    targets.push_back(item.toString().toStdString());
  }
  const auto prefix = present(params, "prefix") ? string(params, "prefix", 256).toStdString() : std::string{};
  const auto native = editor.automation.describe_timeline(targets, prefix);
  QJsonObject result{{"state", state(native.state)}};
  if (native.refusal) {
    result["error"] = QJsonObject{{"code", text(native.refusal->code)}, {"message", text(native.refusal->message)}};
    QJsonArray refused;
    for (const auto& item : native.refused) {
      if (refused.size() == kReceiptRefusals) break;
      refused.append(QJsonObject{{"target", text(item.target)}, {"code", text(item.code)}});
    }
    result["refused"] = refused;
    return result;
  }
  QJsonArray tracks;
  for (const auto& described : native.tracks) {
    const auto& track = *described.track;
    if (track.value_type != AnimationValueType::number || animation_property_requires_step(track.property)) continue;
    QJsonArray keys;
    for (std::size_t i = 0; i < described.described_keys; ++i) {
      const auto& key = track.keys[i];
      const bool last = i + 1 == track.keys.size();
      keys.append(QJsonObject{{"id", text(key.id.text())}, {"frame", key.frame}, {"value", plain(key.value)},
          {"interpolation", text(animation_interpolation_name(key.interpolation))},
          {"arrival", procedure(key.procedure)}, {"departure", procedure(key.departure_procedure)},
          {"connection", QJsonObject{{"left", key.motion_connection.left}, {"right", key.motion_connection.right}}},
          {"dormant", last && (key.procedure || key.departure_procedure)}});
    }
    tracks.append(QJsonObject{{"id", text(track.id.text())}, {"owner", text(track.owner.text())},
        {"property", text(track.property)}, {"enabled", track.enabled},
        {"key_count", static_cast<qint64>(track.keys.size())}, {"keys", keys}});
  }
  result["tracks"] = tracks;
  result["truncated"] = native.truncated;
  return result;
}

bool motion_method(const QString& method) { return method == "motion_edit"; }

QJsonObject motion_mutation(const QString&, const QJsonObject& params, EditorServices& editor) {
  MotionEditRequest request;
  const auto kind = string(params, "kind");
  request.kind = static_cast<MotionEditKind>(token(params, "kind", kKinds));
  if (request.kind != MotionEditKind::profiles) request.keys = key_refs(params);
  switch (request.kind) {
    case MotionEditKind::apply:
      if (!params.contains("procedure")) throw Error("invalid_request", "Name a procedure, or null to remove");
      if (present(params, "procedure")) request.procedure = procedure_spec(params.value("procedure"));
      if (present(params, "side")) request.side = static_cast<MotionKeySide>(token(params, "side", kSides));
      break;
    case MotionEditKind::curve_preset:
      if (present(params, "preset") == params.contains("procedure"))
        throw Error("invalid_request", "Name a curve preset ID or a procedure (null is Linear)");
      if (present(params, "preset")) {
        const auto id = string(params, "preset", 64);
        const auto presets = vecto::ui::windows::curve_presets();
        const auto found = std::ranges::find_if(presets, [&](const auto& p) { return preset_id(p.label) == id; });
        if (found == presets.end()) throw Error("invalid_request", "Unknown curve preset (see the motion catalog)");
        if (found->procedure) {
          const auto& p = *found->procedure;
          request.procedure = MotionProcedureSpec{p.family, p.direction, p.departure, p.arrival, p.amount,
                                                  p.oscillations, p.peak_time, p.tail, p.return_crossing};
        }
      } else if (present(params, "procedure")) {
        request.procedure = procedure_spec(params.value("procedure"));
      }
      break;
    case MotionEditKind::profiles:
      for (const auto& item : array(params, "edits", kMotionProfileEdits)) {
        if (!item.isObject()) throw Error("invalid_request", "A profile edit is an object");
        const auto edit = item.toObject();
        MotionProfileEditSpec spec{key_ref(edit), {}, {}, {}};
        if (present(edit, "arrival")) spec.arrival = procedure_spec(edit.value("arrival"));
        if (present(edit, "departure")) spec.departure = procedure_spec(edit.value("departure"));
        if (present(edit, "connection")) {
          const auto connection = object(edit, "connection");
          spec.connection = MotionConnectionSpec{optional_number(connection, "left"), optional_number(connection, "right")};
        }
        request.profiles.push_back(std::move(spec));
      }
      break;
    case MotionEditKind::position_offset: {
      const auto offset = object(params, "offset");
      request.offset = {number(offset, "x"), number(offset, "y")};
      break;
    }
    case MotionEditKind::bake:
      request.side = present(params, "side") ? static_cast<MotionKeySide>(token(params, "side", kSides)) : MotionKeySide::both;
      if (present(params, "feature_aware")) request.feature_aware = flag(params, "feature_aware");
      request.tolerance = optional_number(params, "tolerance");
      break;
    case MotionEditKind::clear_dormant: break;
  }
  const auto native = editor.automation.edit_motion(state(object(params, "expected"), editor.automation.state()), request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) {
    result["error"] = QJsonObject{{"code", text(native.refusal->code)}, {"message", text(native.refusal->message)}};
    QJsonArray refused;
    for (const auto& item : native.refused) {
      if (refused.size() == kReceiptRefusals) break;
      QJsonObject entry{{"target", text(item.target)}, {"code", text(item.code)}};
      if (!item.property.empty()) entry["key"] = text(item.property);
      refused.append(entry);
    }
    result["refused"] = refused;
    result["refused_count"] = static_cast<int>(native.refused.size());
    return result;
  }
  result["status"] = "committed"; result["committed"] = true;
  result["kind"] = kind;
  if (request.kind == MotionEditKind::bake) {
    QJsonArray tracks;
    for (const auto& t : native.tracks)
      tracks.append(QJsonObject{{"track", text(t.track.text())}, {"first", t.first}, {"last", t.last},
          {"intervals", static_cast<qint64>(t.intervals)}, {"added_keys", static_cast<qint64>(t.added_keys)}});
    result["bake"] = QJsonObject{{"key_count", static_cast<qint64>(native.key_count)},
        {"samples", static_cast<qint64>(native.samples)}, {"tracks", tracks}};
  }
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}
}  // namespace vecto_desktop::automation
