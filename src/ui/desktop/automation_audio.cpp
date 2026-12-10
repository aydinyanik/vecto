#include "automation_audio.hpp"
#include "automation_fields.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_audio.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QJsonArray>
#include <array>
#include <cmath>

// API-030 (docs/slices/API-030-audio-fx.md): the Audio FX catalog, describe and the Audio FX commands.
namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
constexpr int kReceiptRefusals = 48, kReceiptIds = 64;  // receipts stay within the 16 KiB retention reservation
constexpr std::array kKinds{"add_chain", "remove_chains", "rename_chain", "make_unique", "transfer_chain",
    "add_effect", "remove_effects", "duplicate_effects", "move_effects", "transfer_effect", "set", "preset",
    "add_probe", "remove_probes", "rename_probes", "reorder_probes", "duplicate_probes", "probe_curve",
    "probe_beat_source", "add_field", "remove_fields"};
constexpr std::array kTypes{"number", "integer", "boolean", "text", "color", "reference", "optional_reference"};

bool present(const QJsonObject& o, const QString& key) { return o.contains(key) && !o.value(key).isNull(); }
std::vector<std::string> ids(const QJsonObject& o, const QString& key, bool required) {
  if (!present(o, key)) {
    if (required) throw Error("invalid_request", "Expected an array of IDs");
    return {};
  }
  if (!o.value(key).isArray()) throw Error("invalid_request", "Expected an array of IDs");
  const auto items = o.value(key).toArray();
  if (items.size() > static_cast<qsizetype>(kAudioTargets)) throw Error("limit_exceeded", "Name at most 64 IDs");
  std::vector<std::string> result;
  for (const auto& item : items) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 128)
      throw Error("invalid_request", "Every ID must be a bounded nonempty string");
    result.push_back(item.toString().toStdString());
  }
  return result;
}
std::string optional_id(const QJsonObject& o, const QString& key) {
  return present(o, key) ? string(o, key).toStdString() : std::string{};
}
bool flag(const QJsonObject& o, const QString& key) {
  if (!present(o, key)) return false;
  if (!o.value(key).isBool()) throw Error("invalid_request", "Expected a Boolean");
  return o.value(key).toBool();
}
QJsonValue plain(const AnimationValue& v) {
  if (const auto* n = std::get_if<double>(&v)) return *n;
  if (const auto* i = std::get_if<std::int64_t>(&v)) return static_cast<qint64>(*i);
  if (const auto* b = std::get_if<bool>(&v)) return *b;
  if (const auto* s = std::get_if<std::string>(&v)) return text(*s);
  return value(v);
}
QJsonValue optional_text(const std::optional<std::string>& v) { return v ? QJsonValue(text(*v)) : QJsonValue(); }
QJsonArray texts(const std::vector<std::string>& values) {
  QJsonArray result;
  for (const auto& item : values) result.append(text(item));
  return result;
}
QJsonObject member_json(const AudioMemberSpec& spec) {
  QJsonArray choices;
  for (const auto& label : spec.choices) choices.append(text(label));
  const auto type = static_cast<std::size_t>(spec.type);
  return {{"member", text(spec.member)}, {"label", text(spec.label)}, {"units", text(spec.units)},
          {"type", type < kTypes.size() ? kTypes[type] : "number"}, {"minimum", spec.minimum}, {"maximum", spec.maximum},
          {"default", spec.default_value ? QJsonValue(*spec.default_value) : QJsonValue()}, {"step", spec.step},
          {"choices", spec.choices.empty() ? QJsonValue() : QJsonValue(choices)}};
}
// Values by member, and the members with an animation track.
void values_json(QJsonObject& entry, const std::vector<AudioValueView>& values) {
  QJsonObject members;
  QJsonArray keyed;
  for (const auto& item : values) {
    members[text(item.member)] = plain(item.value);
    if (item.keyed) keyed.append(text(item.member));
  }
  entry["values"] = members;
  entry["keyed"] = keyed;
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
QJsonObject clip_json(const Document& document, const AudioClipView& clip) {
  QJsonArray chains, probes;
  for (const auto& chain : clip.chains) {
    QJsonArray effects;
    for (const auto& effect : chain.effects) {
      QJsonObject item{{"id", text(effect.id)}, {"kind", text(effect.kind)}, {"label", text(effect.label)},
                       {"enabled", effect.enabled}};
      values_json(item, effect.values);
      QJsonArray fields;
      for (std::size_t i = 0; i < effect.fields.size(); ++i) {
        auto layer = field_layer_json(document, effect.fields[i]);
        layer["probe_position"] = static_cast<qint64>(effect.fields[i].probe_position);
        layer["keyed"] = texts(effect.field_keyed[i]);
        fields.append(layer);
      }
      item["fields"] = fields;
      effects.append(item);
    }
    chains.append(QJsonObject{{"id", text(chain.id)}, {"definition", text(chain.definition)}, {"name", text(chain.name)},
        {"enabled", chain.enabled}, {"keyed", chain.enabled_keyed ? QJsonArray{"enabled"} : QJsonArray{}},
        {"linked", texts(chain.linked)}, {"effects", effects}});
  }
  for (const auto& probe : clip.probes) {
    QJsonObject item{{"id", text(probe.id)}, {"name", text(probe.name)}, {"curve", optional_text(probe.curve)},
                     {"beat_source", optional_text(probe.beat_source)}};
    values_json(item, probe.values);
    probes.append(item);
  }
  return {{"id", text(clip.id)}, {"name", text(clip.name)}, {"kind", clip.editorial_audio ? "audio" : "video"},
          {"locked", clip.locked}, {"chains", chains}, {"probes", probes}};
}

AudioEditRequest edit_request(const QJsonObject& params) {
  AudioEditRequest request;
  const auto kind = string(params, "kind", 32);
  const auto found = std::ranges::find_if(kKinds, [&](const char* token) { return kind == QLatin1String(token); });
  if (found == kKinds.end()) throw Error("invalid_request", "Unknown audio edit kind");
  request.kind = static_cast<AudioEditKind>(found - kKinds.begin());
  request.targets = ids(params, "targets", true);
  request.effect_kind = optional_id(params, "effect");
  request.member = optional_id(params, "member");
  if (request.kind == AudioEditKind::set) {
    const auto v = params.value("value");
    if (v.isBool()) request.value = v.toBool();
    else if (v.isDouble() && std::isfinite(v.toDouble())) request.value = v.toDouble();
    else if (v.isString() && v.toString().toUtf8().size() <= 64) request.value = v.toString().toStdString();
    else throw Error("invalid_request", "value is a finite number, a Boolean or a mode label");
  }
  if (present(params, "name")) request.name = string(params, "name", 1024).toStdString();
  request.destination = optional_id(params, "destination");
  request.before = optional_id(params, "before");
  request.copy = flag(params, "copy");
  request.linked = flag(params, "linked");
  if (present(params, "direction")) {
    const auto direction = number(params, "direction");
    request.direction = direction == -1 ? -1 : direction == 1 ? 1 : 0;
  }
  if (present(params, "position")) {
    const auto position = number(params, "position");
    if (std::floor(position) != position || position < 0 || position > 1e6)
      throw Error("invalid_request", "position is a zero-based integer index");
    request.position = static_cast<std::int64_t>(position);
  }
  request.reference = optional_id(params, "reference");
  request.parameter = optional_id(params, "parameter");
  request.field = optional_id(params, "field");
  request.preset = optional_id(params, "preset");
  return request;
}
}  // namespace

QJsonObject audio_catalog() {
  QJsonArray kinds, probe, presets;
  for (const auto& kind : automation_audio_kinds()) {
    QJsonArray members;
    for (const auto& spec : kind.members) members.append(member_json(spec));
    kinds.append(QJsonObject{{"kind", text(kind.token)}, {"label", text(kind.label)}, {"members", members}});
  }
  for (const auto& spec : automation_audio_probe_members()) probe.append(member_json(spec));
  for (const auto& preset : kAudioChorusPresets) presets.append(text(preset.name));
  return {{"kinds", kinds}, {"probe_members", probe}, {"chorus_presets", presets},
          {"limits", QJsonObject{{"chains_per_clip", static_cast<int>(kAudioChainLimit)},
                                 {"effects_per_chain", static_cast<int>(kAudioEffectLimit)},
                                 {"probes_per_clip", static_cast<int>(kAudioProbeLimit)}}}};
}

QJsonObject describe_audio(EditorServices& editor, const QJsonObject& params) {
  const auto targets = ids(params, "targets", false), artboards = ids(params, "artboards", false);
  const auto native = editor.automation.describe_audio(targets, artboards);
  QJsonObject result{{"state", state(native.state)}, {"consistency", "authored_base_values"}};
  if (native.refusal) return with_refusal(result, *native.refusal, native.refused);
  QJsonArray clips;
  const auto& document = editor.session.document();
  for (const auto& clip : native.clips) clips.append(clip_json(document, clip));
  result["clips"] = clips;
  result["truncated"] = native.truncated;
  return result;
}

bool audio_method(const QString& method) { return method == "audio_edit"; }

QJsonObject audio_mutation(const QJsonObject& params, EditorServices& editor) {
  const auto expected = state(object(params, "expected"), editor.automation.state());
  const auto request = edit_request(params);
  const auto native = editor.automation.edit_audio(expected, request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return with_refusal(result, *native.refusal, native.refused);
  QJsonArray created;
  for (const auto& id : native.created) {
    if (created.size() == kReceiptIds) break;
    created.append(text(id));
  }
  result["status"] = "committed";
  result["committed"] = true;
  result["kind"] = kKinds[static_cast<std::size_t>(request.kind)];
  result["created"] = created;
  if (native.destination_owner) result["destination_owner"] = text(native.destination_owner->text());
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}
}  // namespace vecto_desktop::automation
