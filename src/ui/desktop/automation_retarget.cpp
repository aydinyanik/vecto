#include "automation_retarget.hpp"

#include "automation_protocol.hpp"
#include "../windows/rig_synonym_settings.hpp"
#include "vecto/core/automation_retarget.hpp"
#include "vecto/core/character_definition.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/rig_name_words.hpp"
#include "vecto/core/session_commands.hpp"

#include <QtCore/QJsonArray>

#include <algorithm>
#include <array>

// Retargeting R2 (docs/plans/animation-layers-and-clips.md section 10.2): Retarget Maps as JSON, read and written
// through the same TimelineCommands as the Retarget Map window.
namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
// RetargetMapEditKind order.
constexpr std::array kKinds{"create", "set", "remove", "reverse", "mirror"};

bool present(const QJsonObject& o, const QString& key) { return o.contains(key) && !o.value(key).isNull(); }

QJsonArray items(const QJsonObject& o, const QString& key, qsizetype limit) {
  if (!o.value(key).isArray()) throw Error("invalid_request", "Expected an array");
  const auto values = o.value(key).toArray();
  if (values.size() > limit) throw Error("limit_exceeded", "Too many entries");
  return values;
}

QString id_text(const QJsonValue& value) {
  if (!value.isString() || value.toString().isEmpty() || value.toString().size() > 128)
    throw Error("invalid_request", "Every ID must be a bounded nonempty string");
  return value.toString();
}

Uuid uuid(const QJsonValue& value) {
  const auto text = id_text(value).toStdString();
  if (!is_uuid_v7(text)) throw Error("invalid_request", "IDs are UUIDs");
  return Uuid{text};
}

bool boolean(const QJsonObject& o, const QString& key) {
  if (!o.value(key).isBool()) throw Error("invalid_request", "Expected a Boolean");
  return o.value(key).toBool();
}

QJsonObject refused(QJsonObject result, const LifecycleRefusal& refusal,
                    const std::vector<PropertyTargetRefusal>& targets) {
  result["error"] = QJsonObject{{"code", text(refusal.code)}, {"message", text(refusal.message)}};
  QJsonArray list;
  for (const auto& item : targets) {
    if (list.size() == 48) break;
    list.append(QJsonObject{{"target", text(item.target)}, {"code", text(item.code)}});
  }
  result["refused"] = list;
  return result;
}

QJsonValue optional_id(const Uuid& id) { return id.empty() ? QJsonValue() : QJsonValue(text(id.text())); }

QJsonValue optional_text(const std::string& value) { return value.empty() ? QJsonValue() : QJsonValue(text(value)); }

QJsonArray ids(const std::vector<Uuid>& values) {
  QJsonArray list;
  for (const auto& id : values) list.append(text(id.text()));
  return list;
}

// The chain's name in the character rooted at `owner`; null when either is gone.
QJsonValue chain_name(const Document& document, const Uuid& owner, const Uuid& chain) {
  const auto* definition = document.characters.find(owner);
  if (!definition) return {};
  const auto found = std::ranges::find(definition->chains, chain, &CharacterChain::id);
  return found == definition->chains.end() ? QJsonValue() : QJsonValue(text(found->name));
}

QJsonObject encode(const RetargetChainPair& pair) {
  return {{"source_chain", text(pair.source_chain.text())},
          {"target_chain", text(pair.target_chain.text())},
          {"transfer", text(retarget_transfer_name(pair.transfer))},
          {"translation", text(retarget_translation_name(pair.translation))},
          {"ratio", pair.ratio ? QJsonValue(*pair.ratio) : QJsonValue()}};
}

// A pair with its chain names, as the report and the suggestions show it.
QJsonObject encode_named(const Document& document, const RetargetMap& map, const RetargetChainPair& pair) {
  auto entry = encode(pair);
  entry["source_chain_name"] = chain_name(document, map.source, pair.source_chain);
  entry["target_chain_name"] = chain_name(document, map.target, pair.target_chain);
  return entry;
}

QJsonObject encode_report(const Document& document, const RetargetMap& map, const RetargetMapReport& report) {
  QJsonArray pairs;
  for (const auto& row : report.pairs) {
    auto entry = encode_named(document, map, row.pair);
    QJsonArray parts;
    for (const auto& link : row.parts)
      parts.append(QJsonObject{{"source", text(link.source.text())}, {"target", text(link.target.text())}});
    entry["parts"] = parts;
    entry["by_fraction"] = row.by_fraction;
    // The pair's own `ratio` is the override; the row shows the ratio playback uses.
    entry["ratio_override"] = entry.value("ratio");
    entry["measured_ratio"] = row.measured_ratio;
    entry["ratio"] = row.ratio;
    entry["held_ik_tags"] = ids(row.held_ik_tags);
    entry["driven_ik_tags"] = ids(row.driven_ik_tags);
    entry["problem"] = optional_text(row.problem);
    pairs.append(entry);
  }
  QJsonArray unpaired;
  for (const auto& row : report.unpaired) {
    unpaired.append(QJsonObject{{"kind", text(retarget_item_kind_name(row.kind))},
                                {"item", optional_id(row.item)},
                                {"name", text(row.name)},
                                {"skipped", row.skipped}});
  }
  return {{"pairs", pairs},
          {"unpaired", unpaired},
          {"target_only_chains", ids(report.target_only_chains)},
          {"source_root", optional_id(report.source_root)},
          {"target_root", optional_id(report.target_root)},
          {"size_ratio", report.size_ratio},
          {"problem", optional_text(report.problem)},
          {"refusal", optional_text(report.refusal)}};
}

// The stored map, in the shape `set` takes back, with its measured ratio, report and suggestions.
QJsonObject encode(const Document& document, const RetargetMapView& view) {
  const auto& map = view.map;
  QJsonArray pairs;
  for (const auto& pair : map.pairs) pairs.append(encode(pair));
  QJsonObject entry{{"id", text(map.id.text())},
                    {"source", text(map.source.text())},
                    {"target", text(map.target.text())},
                    {"pairs", pairs},
                    {"skipped", ids(map.skipped)},
                    {"skip_later", map.skip_later},
                    {"root_motion", text(root_motion_name(map.root_motion))},
                    {"facing", text(retarget_facing_name(map.facing))},
                    {"size_ratio", map.size_ratio ? QJsonValue(*map.size_ratio) : QJsonValue()},
                    {"measured_size_ratio", view.report.measured_size_ratio},
                    {"report", encode_report(document, map, view.report)}};
  if (view.suggestions) {
    QJsonArray suggestions;
    for (const auto& pair : *view.suggestions) suggestions.append(encode_named(document, map, pair));
    entry["suggestions"] = suggestions;
  }
  return entry;
}

// A whole map: `pairs` is required; absent fields take their defaults; absent source or target keep the stored
// ones. Report fields (measured_size_ratio, report, suggestions) are ignored.
RetargetMap decode(const QJsonObject& o) {
  RetargetMap map;
  if (present(o, "source")) map.source = uuid(o.value("source"));
  if (present(o, "target")) map.target = uuid(o.value("target"));
  for (const auto& item : items(o, "pairs", static_cast<qsizetype>(kMaximumCharacterChains))) {
    if (!item.isObject())
      throw Error("invalid_request", "A pair is {source_chain, target_chain, transfer?, translation?, ratio?}");
    const auto entry = item.toObject();
    RetargetChainPair pair{uuid(entry.value("source_chain")), uuid(entry.value("target_chain")),
                           RetargetTransfer::rotation};
    if (present(entry, "transfer")) {
      const auto transfer = parse_retarget_transfer(string(entry, "transfer", 16).toStdString());
      if (!transfer) throw Error("invalid_request", "transfer is rotation, ik or off");
      pair.transfer = *transfer;
    }
    if (present(entry, "translation")) {
      const auto translation = parse_retarget_translation(string(entry, "translation", 16).toStdString());
      if (!translation) throw Error("invalid_request", "translation is none, scaled or absolute");
      pair.translation = *translation;
    }
    if (present(entry, "ratio")) {
      const auto ratio = number(entry, "ratio");
      if (ratio <= 0.0) throw Error("invalid_request", "ratio is a number above 0, or null for the measured one");
      pair.ratio = ratio;
    }
    map.pairs.push_back(pair);
  }
  if (present(o, "skipped")) {
    const auto limit = static_cast<qsizetype>(kMaximumCharacterChains * kMaximumCharacterChainParts);
    for (const auto& item : items(o, "skipped", limit)) map.skipped.push_back(uuid(item));
  }
  if (present(o, "skip_later")) map.skip_later = boolean(o, "skip_later");
  if (present(o, "root_motion")) {
    const auto motion = parse_root_motion(string(o, "root_motion", 32).toStdString());
    if (!motion) throw Error("invalid_request", "root_motion is absolute, in_place or relative");
    map.root_motion = *motion;
  }
  if (present(o, "facing")) {
    const auto facing = parse_retarget_facing(string(o, "facing", 16).toStdString());
    if (!facing) throw Error("invalid_request", "facing is same or opposite");
    map.facing = *facing;
  }
  if (present(o, "size_ratio")) {
    const auto ratio = number(o, "size_ratio");
    if (ratio <= 0.0) throw Error("invalid_request", "size_ratio is a number above 0, or null for the measured one");
    map.size_ratio = ratio;
  }
  return map;
}

std::string optional_id_param(const QJsonObject& params, const QString& key) {
  return present(params, key) ? id_text(params.value(key)).toStdString() : std::string{};
}
}  // namespace

QJsonObject describe_retarget_maps(EditorServices& editor, const QJsonObject& params) {
  RetargetMapDescribeRequest request;
  if (present(params, "maps"))
    for (const auto& item : items(params, "maps", static_cast<qsizetype>(kRetargetMapsDescribed)))
      request.maps.push_back(id_text(item).toStdString());
  request.source = optional_id_param(params, "source");
  request.target = optional_id_param(params, "target");
  request.clip_source = optional_id_param(params, "clip_source");
  const bool suggest = present(params, "suggest") && boolean(params, "suggest");
  const auto synonyms = suggest ? vecto::ui::windows::installed_rig_synonyms() : RigSynonyms{};
  if (suggest) request.synonyms = &synonyms;
  const auto native = editor.automation.describe_retarget_maps(request);
  QJsonObject result{{"state", state(native.state)}};
  if (native.refusal) return refused(result, *native.refusal, native.refused);
  const auto& document = editor.session.document();
  QJsonArray maps;
  for (const auto& view : native.maps) maps.append(encode(document, view));
  result["maps"] = maps;
  return result;
}

bool retarget_map_method(const QString& method) { return method == "retarget_map_edit"; }

QJsonObject retarget_map_mutation(const QJsonObject& params, EditorServices& editor) {
  const auto expected = state(object(params, "expected"), editor.automation.state());
  RetargetMapEditRequest request;
  const auto kind = string(params, "kind", 16);
  const auto found = std::ranges::find(kKinds, kind.toStdString());
  if (found == kKinds.end()) throw Error("invalid_request", "kind is create, set, remove, reverse or mirror");
  request.kind = static_cast<RetargetMapEditKind>(found - kKinds.begin());
  if (request.kind == RetargetMapEditKind::create) {
    request.source = id_text(params.value("source")).toStdString();
    request.target = id_text(params.value("target")).toStdString();
  } else if (request.kind == RetargetMapEditKind::set) {
    // The whole map; its ID names the map to replace.
    const auto map = object(params, "map");
    request.map = id_text(map.value("id")).toStdString();
    request.value = decode(map);
  } else {
    request.map = id_text(params.value("map")).toStdString();
  }
  const auto synonyms = vecto::ui::windows::installed_rig_synonyms();
  request.synonyms = &synonyms;
  const auto native = editor.automation.edit_retarget_maps(expected, request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return refused(result, *native.refusal, native.refused);
  result["status"] = "committed";
  result["committed"] = true;
  result["kind"] = kind;
  result["map"] = text(native.map);
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
                                  {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()},
                                  {"stack", "document_undo"}};
  return result;
}

}  // namespace vecto_desktop::automation
