#include "automation_objects.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/artboard_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/group_intent.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/storyboard_voice.hpp"
#include <QtCore/QJsonArray>
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string_view>

namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
// Receipts stay within the 16 KiB per-record retention reservation.
constexpr int kReceiptIds = 64, kReceiptRefusals = 48;

template <std::size_t N>
std::size_t token(const QJsonObject& o, const QString& key, const std::array<const char*, N>& tokens) {
  const auto value = string(o, key);
  for (std::size_t i = 0; i < N; ++i) if (value == tokens[i]) return i;
  throw Error("invalid_request", "Unknown enumeration token");
}

bool boolean(const QJsonObject& o, const QString& key) {
  if (!o.value(key).isBool()) throw Error("invalid_request", "Expected a boolean");
  return o.value(key).toBool();
}

std::string bounded_name(const QJsonObject& o) {
  if (!o.value("name").isString() || o.value("name").toString().toUtf8().size() > 256)
    throw Error("invalid_request", "Names are strings of at most 256 bytes");
  return o.value("name").toString().toStdString();
}

QJsonArray ids(const std::vector<Uuid>& values) {
  QJsonArray result;
  for (const auto& id : values) {
    if (result.size() == kReceiptIds) break;
    result.append(text(id.text()));
  }
  return result;
}

QJsonObject history(bool recorded, const std::string& label) {
  return {{"recorded", recorded}, {"label", recorded ? QJsonValue(text(label)) : QJsonValue()}, {"stack", "document_undo"}};
}

QJsonObject object_edit(const QJsonObject& params, EditorServices& editor) {
  ObjectEditRequest request;
  request.kind = static_cast<ObjectEditKind>(
      token(params, "kind", std::array{"rename", "duplicate", "delete", "enabled", "visibility", "locks", "instance"}));
  if (!params.value("targets").isArray()) throw Error("invalid_request", "targets must be an array");
  const auto targets = params.value("targets").toArray();
  if (targets.size() > static_cast<qsizetype>(kObjectTargets)) throw Error("limit_exceeded", "Edit at most 256 objects");
  for (const auto& item : targets) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 128)
      throw Error("invalid_request", "Every target must be a bounded nonempty string");
    request.targets.push_back(item.toString().toStdString());
  }
  if (request.kind == ObjectEditKind::rename) request.name = bounded_name(params);
  if (request.kind == ObjectEditKind::enabled) request.enabled = boolean(params, "enabled");
  if (request.kind == ObjectEditKind::visibility)
    request.visibility = static_cast<Visibility>(token(params, "visibility", std::array{"inherit", "on", "off"}));
  if (request.kind == ObjectEditKind::locks) {
    const auto locks = object(params, "locks");
    // alpha: Protect Alpha on Paint Layers and Drawing Layers.
    static constexpr std::array<std::pair<const char*, LockScope>, 5> scopes{{{"selection", LockScope::selection},
        {"transform", LockScope::transform}, {"hierarchy", LockScope::hierarchy}, {"full_branch", LockScope::full_branch},
        {"alpha", LockScope::alpha}}};
    for (const auto& key : locks.keys())
      if (std::ranges::none_of(scopes, [&](const auto& scope) { return key == scope.first; }))
        throw Error("invalid_request", "Lock scopes are selection, transform, hierarchy, full_branch and alpha");
    for (const auto& [name, scope] : scopes)
      if (locks.contains(name)) { request.lock_mask.set(scope, true); request.locks.set(scope, boolean(locks, name)); }
  }
  if (params.contains("frame") && !params.value("frame").isNull()) request.frame = number(params, "frame");
  const auto native = editor.automation.edit_objects(state(object(params, "expected"), editor.automation.state()), request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) {
    result["error"] = QJsonObject{{"code", text(native.refusal->code)}, {"message", text(native.refusal->message)}};
    QJsonArray refused;
    for (const auto& item : native.refused) {
      if (refused.size() == kReceiptRefusals) break;
      refused.append(QJsonObject{{"target", text(item.target)}, {"code", text(item.code)}});
    }
    result["refused"] = refused;
    result["refused_count"] = static_cast<int>(native.refused.size());
    return result;
  }
  result["status"] = "committed"; result["committed"] = true;
  result["changed"] = ids(native.changed);
  result["changed_count"] = static_cast<int>(native.changed.size());
  if (request.kind == ObjectEditKind::duplicate || request.kind == ObjectEditKind::instance) {
    result["created"] = ids(native.created);
    result["created_count"] = static_cast<int>(native.created.size());
    QJsonArray mapping;
    for (const auto& [source, copy] : native.duplicated)
      mapping.append(QJsonObject{{"source", text(source.text())}, {"copy", text(copy.text())}});
    result["mapping"] = mapping;
    result["mapping_truncated"] = native.mapping_truncated;
  }
  result["frame"] = request.frame ? QJsonValue(*request.frame) : QJsonValue();
  result["history"] = history(native.history_recorded, native.label);
  return result;
}

std::size_t index_of(const QJsonObject& o) {
  const auto index = number(o, "index");
  if (std::floor(index) != index || index < 0 || index > 65536) throw Error("invalid_request", "index is a non-negative integer");
  return static_cast<std::size_t>(index);
}

std::vector<std::string> id_list(const QJsonObject& o, const QString& key) {
  if (!o.value(key).isArray()) throw Error("invalid_request", "Expected an array of IDs");
  const auto items = o.value(key).toArray();
  if (items.size() > static_cast<qsizetype>(kStoryboardShots)) throw Error("limit_exceeded", "Name at most 256 IDs");
  std::vector<std::string> result;
  for (const auto& item : items) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 128)
      throw Error("invalid_request", "Every ID must be a bounded nonempty string");
    result.push_back(item.toString().toStdString());
  }
  return result;
}

bool present(const QJsonObject& o, const QString& key) { return o.contains(key) && !o.value(key).isNull(); }

// shot: name, action, dialogue, voice, details ({group: choice or null}), start and length,
// any combination in one call.
void shot_request(const QJsonObject& params, ArtboardEditRequest& request) {
  request.shots = {string(params, "shot").toStdString()};
  const auto shot_text = [&](const QString& key) -> std::optional<std::string> {
    if (!present(params, key)) return std::nullopt;
    const auto value = params.value(key);
    if (!value.isString() || value.toString().toUtf8().size() > static_cast<qsizetype>(kMaximumShotText))
      throw Error("limit_exceeded", "Shot action and dialogue are strings of at most 4096 bytes");
    return value.toString().toStdString();
  };
  if (present(params, "name")) request.shot_name = bounded_name(params);
  request.action = shot_text("action");
  request.dialogue = shot_text("dialogue");
  if (present(params, "voice")) {
    const auto value = params.value("voice");
    if (!value.isString() || value.toString().size() > 64)
      throw Error("invalid_request", "voice is a voice id such as af_heart, or an empty string for none");
    request.voice = value.toString().toStdString();
  }
  if (present(params, "start")) request.start = number(params, "start");
  if (present(params, "length")) request.length = number(params, "length");
  if (!present(params, "details")) return;
  if (!params.value("details").isObject())
    throw Error("invalid_request", "details is an object of detail group to choice (or null to clear)");
  const auto details = params.value("details").toObject();
  for (auto it = details.begin(); it != details.end(); ++it) {
    const auto key = it.key().toStdString();
    const auto group = std::ranges::find(kShotDetailGroups, std::string_view(key), &ShotDetailGroup::token);
    if (group == kShotDetailGroups.end()) throw Error("invalid_request", "Unknown shot detail group");
    const auto detail = ShotDetail(group - kShotDetailGroups.begin());
    if (it.value().isNull()) {
      request.details.emplace_back(detail, std::uint8_t{0});
      continue;
    }
    const auto choice = it.value().isString()
        ? shot_choice_value(detail, it.value().toString().toStdString())
        : std::nullopt;
    if (!choice) throw Error("invalid_request", "Unknown choice for a shot detail group");
    request.details.emplace_back(detail, *choice);
  }
}

// place / add_shots / new_shot / reorder_shots / shot (Stage 12b storyboard).
void storyboard_request(const QJsonObject& params, ArtboardEditRequest& request) {
  using enum ArtboardEditKind;
  const auto kind = request.kind;
  if (kind == place) {
    request.source = string(params, "source").toStdString();
    if (present(params, "parent")) request.parent = string(params, "parent").toStdString();
  }
  if (kind == place || kind == add_shots || kind == new_shot)
    request.index = present(params, "index") ? index_of(params) : kArtboardIndexEnd;
  if (kind == add_shots) request.sources = id_list(params, "sources");
  if (kind == reorder_shots) request.shots = id_list(params, "shots");
  if (kind == shot) shot_request(params, request);
}

QJsonObject artboard_edit(const QJsonObject& params, EditorServices& editor) {
  ArtboardEditRequest request;
  request.kind = static_cast<ArtboardEditKind>(token(params, "kind",
      std::array{"create", "duplicate", "activate", "rename", "resize", "reorder", "delete", "page", "fit",
                 "place", "add_shots", "new_shot", "reorder_shots", "shot", "columns", "move"}));
  if (request.kind != ArtboardEditKind::create && request.kind != ArtboardEditKind::columns &&
      request.kind != ArtboardEditKind::move)
    request.target = string(params, "target").toStdString();
  if (request.kind == ArtboardEditKind::columns) {
    const auto columns = number(params, "columns");
    if (std::floor(columns) != columns || columns < 1 || columns > kMaximumArtboardColumns)
      throw Error("out_of_range", "columns is a whole number from 1 to 64");
    request.columns = static_cast<std::int32_t>(columns);
  }
  if (request.kind == ArtboardEditKind::move) {
    request.artboards = id_list(params, "artboards");
    request.index = present(params, "index") ? index_of(params) : kArtboardIndexEnd;
  }
  storyboard_request(params, request);
  if (request.kind == ArtboardEditKind::rename) request.name = bounded_name(params);
  if (request.kind == ArtboardEditKind::resize) {
    request.width = number(params, "width");
    request.height = number(params, "height");
    if (params.contains("anchor"))
      request.anchor = static_cast<ResizeAnchor>(token(params, "anchor", std::array{"top_left", "top_center", "top_right",
          "center_left", "center", "center_right", "bottom_left", "bottom_center", "bottom_right"}));
  }
  if (request.kind == ArtboardEditKind::reorder) request.index = index_of(params);
  if (request.kind == ArtboardEditKind::background && params.contains("transparent"))
    request.transparent = boolean(params, "transparent");
  if (request.kind == ArtboardEditKind::background && params.contains("seamless"))
    request.seamless = static_cast<ArtboardSeamless>(token(params, "seamless",
        std::array{"off", "both", "horizontal", "vertical"}));
  if (request.kind == ArtboardEditKind::fit && params.contains("objects")) {
    if (!params.value("objects").isArray()) throw Error("invalid_request", "objects must be an array");
    const auto objects = params.value("objects").toArray();
    if (objects.size() > static_cast<qsizetype>(kHierarchyTargets)) throw Error("limit_exceeded", "Name at most 256 objects");
    for (const auto& item : objects) {
      if (!item.isString()) throw Error("invalid_request", "Every object must be an ID");
      request.objects.push_back(item.toString().toStdString());
    }
  }
  const auto native = editor.automation.edit_artboard(state(object(params, "expected"), editor.automation.state()), request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) {
    result["error"] = QJsonObject{{"code", text(native.refusal->code)}, {"message", text(native.refusal->message)}};
    return result;
  }
  result["status"] = "committed"; result["committed"] = true;
  result["artboard"] = text(native.artboard.text());
  result["changed"] = native.changed;
  if (request.kind == ArtboardEditKind::place || request.kind == ArtboardEditKind::add_shots ||
      request.kind == ArtboardEditKind::new_shot) {
    result["created"] = ids(native.created);
    result["created_count"] = static_cast<int>(native.created.size());
  }
  result["active_artboard"] = text(native.state.artboard.text());
  result["history"] = history(native.history_recorded, native.label);
  return result;
}

// A shot's set detail groups: {group token: choice token}.
QJsonObject shot_details(const ShotDetails& details) {
  QJsonObject result;
  for (std::size_t index = 0; index < kShotDetailCount; ++index)
    if (const auto* choice = shot_choice(details, ShotDetail(index)))
      result[text(kShotDetailGroups[index].token)] = text(choice->token);
  return result;
}

// The shot-list vocabulary: every detail group and its choices, in flyout order.
QJsonArray shot_vocabulary_json() {
  QJsonArray groups;
  for (const auto& group : kShotDetailGroups) {
    QJsonArray choices;
    for (const auto& choice : group.choices)
      choices.append(QJsonObject{{"token", text(choice.token)}, {"label", text(choice.label)},
          {"abbreviation", text(choice.abbreviation)}, {"description", text(choice.description)}});
    groups.append(QJsonObject{{"token", text(group.token)}, {"label", text(group.label)}, {"choices", choices}});
  }
  return groups;
}
}  // namespace

QJsonObject describe_storyboard(EditorServices& editor, const QJsonObject& params) {
  const auto& document = editor.session.document();
  const auto target = string(params, "board").toStdString();
  const auto& boards = document.artboards();
  const auto board = std::ranges::find_if(boards, [&](const ArtboardIntent& b) { return b.id.text() == target; });
  if (board == boards.end()) throw Error("not_found", "The board does not exist");
  const auto shots = editor.artboards.storyboard_shots(board->id);
  QJsonArray items;
  for (const auto& id : shots) {
    if (items.size() == static_cast<qsizetype>(kStoryboardShots)) break;
    const auto& timing = *document.find_group(id)->composition;
    const auto* source = document.find_artboard(timing.source);
    items.append(QJsonObject{{"id", text(id.text())}, {"name", text(document.name_of(id))},
        {"source", text(timing.source.text())}, {"source_name", source ? QJsonValue(text(source->name)) : QJsonValue()},
        {"in_seconds", timing.in_seconds}, {"out_seconds", timing.out_seconds},
        {"length", std::max(0.0, timing.out_seconds - timing.in_seconds)},
        {"action", text(timing.action)}, {"dialogue", text(timing.dialogue)},
        {"voice", text(timing.voice)},
        {"voice_state", text(kShotVoiceStateTokens[std::size_t(shot_voice_state(timing,
            !timing.voice_clip.text().empty() && document.raster.find_image(timing.voice_clip)))])},
        {"voice_clip", timing.voice_clip.text().empty() ? QJsonValue() : QJsonValue(text(timing.voice_clip.text()))},
        {"details", shot_details(timing.details)}, {"camera", text(shot_camera_line(timing.details))},
        {"locked", document.effective_lock(id, LockScope::full_branch)}});
  }
  return {{"board", text(board->id.text())}, {"name", text(board->name)}, {"shots", items},
      {"shot_count", static_cast<int>(shots.size())}, {"truncated", shots.size() > kStoryboardShots},
      {"vocabulary", shot_vocabulary_json()}, {"state", state(editor.automation.state())}};
}

bool object_method(const QString& method) { return method == "object_edit" || method == "artboard_edit"; }

QJsonObject object_mutation(const QString& method, const QJsonObject& params, EditorServices& editor) {
  return method == "object_edit" ? object_edit(params, editor) : artboard_edit(params, editor);
}
}  // namespace vecto_desktop::automation
