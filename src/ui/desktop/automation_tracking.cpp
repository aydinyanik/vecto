#include "automation_tracking.hpp"
#include "automation_protocol.hpp"
#include "automation_tracking_json.hpp"
#include "vecto/core/automation_tracking.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QJsonArray>
#include <array>
#include <cmath>

// API-028 (docs/slices/API-028-tracking.md): tracking describe, per-frame samples and the native tracking edits.
namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
constexpr int kReceiptRefusals = 48;  // receipts stay within the 16 KiB retention reservation
constexpr std::array kKinds{"create", "add_track", "remove_tracks", "rename_tracks", "track_values", "bind",
                            "create_nulls", "stabilize"};

QJsonObject xy(const Point& p) { return {{"x", p.x}, {"y", p.y}}; }
QJsonObject track_json(const TrackingTrackView& t) {
  return {{"id", text(t.id)}, {"name", text(t.name)}, {"kind", text(t.kind)}, {"automatic", t.automatic},
          {"enabled", t.enabled}, {"locked", t.locked}, {"key_smooth", t.key_smooth}, {"pattern", xy(t.pattern)},
          {"search", xy(t.search)}, {"attach", xy(t.attach)},
          {"seed", QJsonObject{{"x", t.seed.x}, {"y", t.seed.y}, {"pts", static_cast<qint64>(t.seed_pts)},
                               {"seconds", t.seed_seconds}}},
          {"keys", static_cast<qint64>(t.keys)},
          {"coverage", QJsonObject{{"samples", static_cast<qint64>(t.samples)}, {"valid", static_cast<qint64>(t.valid)},
                                   {"gaps", static_cast<qint64>(t.gaps)}, {"excluded", static_cast<qint64>(t.excluded)},
                                   {"lost", t.lost},
                                   {"first_pts", t.valid ? QJsonValue(static_cast<qint64>(t.first_pts)) : QJsonValue()},
                                   {"last_pts", t.valid ? QJsonValue(static_cast<qint64>(t.last_pts)) : QJsonValue()},
                                   {"mean_error", t.mean_error}}}};
}
QJsonObject tracker_json(const TrackingTrackerView& v) {
  QJsonArray tracks;
  for (const auto& t : v.tracks) tracks.append(track_json(t));
  return {{"id", text(v.id)}, {"name", text(v.name)}, {"footage", text(v.footage)},
          {"source", QJsonObject{{"width", static_cast<qint64>(v.width)}, {"height", static_cast<qint64>(v.height)}}},
          {"algorithm", text(v.algorithm)}, {"status", text(v.status)}, {"solved", v.solved},
          {"masks", static_cast<qint64>(v.masks)}, {"track_count", static_cast<qint64>(v.track_count)}, {"tracks", tracks}};
}

TrackingEditRequest edit_request(const QJsonObject& params) {
  const auto token = string(params, "kind");
  const auto found = std::ranges::find_if(kKinds, [&](const char* k) { return token == k; });
  if (found == kKinds.end()) throw Error("invalid_request", "Unknown tracking edit kind");
  TrackingEditRequest request;
  request.kind = static_cast<TrackingEditKind>(found - kKinds.begin());
  using Kind = TrackingEditKind;
  const auto kind = request.kind;
  if (kind == Kind::create) {
    request.footage = string(params, "footage").toStdString();
    return request;
  }
  request.tracker = string(params, "tracker").toStdString();
  if (kind == Kind::add_track) {
    request.frame = frame_of(params, "frame");
    request.position = {number(params, "x"), number(params, "y")};
    return request;
  }
  request.tracks = id_array(params, "tracks", true);
  if (kind == Kind::rename_tracks) request.name = string(params, "name").toStdString();
  if (kind == Kind::bind) {
    request.targets = id_array(params, "targets", true);
    if (params.contains("constraint")) request.constraint = string(params, "constraint").toStdString();
  }
  if (kind == Kind::track_values) {
    if (!params.value("values").isObject()) throw Error("invalid_request", "values is an object of name: value");
    const auto values = params.value("values").toObject();
    if (values.size() > static_cast<qsizetype>(kTrackingValues)) throw Error("limit_exceeded", "Name at most 8 values");
    for (auto it = values.begin(); it != values.end(); ++it) {
      if (it.key().toUtf8().size() > 128) throw Error("invalid_request", "Value names have at most 128 bytes");
      const auto v = it.value();
      PropertyValue value;
      if (v.isBool()) value = v.toBool();
      else if (v.isDouble()) value = v.toDouble();
      else throw Error("invalid_request", "A value is a number or Boolean");
      request.values.emplace_back(it.key().toStdString(), std::move(value));
    }
  }
  return request;
}
}  // namespace

QJsonObject with_tracking_refusal(QJsonObject result, const LifecycleRefusal& refusal,
                                  const std::vector<PropertyTargetRefusal>& targets) {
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
std::int32_t frame_of(const QJsonObject& o, const QString& key) {
  const auto value = number(o, key);
  if (std::floor(value) != value || std::abs(value) > 1000000000) throw Error("invalid_request", "Frames are integers");
  return static_cast<std::int32_t>(value);
}
std::vector<std::string> id_array(const QJsonObject& o, const QString& key, bool required) {
  if (!o.contains(key) || o.value(key).isNull()) {
    if (required) throw Error("invalid_request", "Expected an array of IDs");
    return {};
  }
  if (!o.value(key).isArray()) throw Error("invalid_request", "Expected an array of IDs");
  const auto items = o.value(key).toArray();
  if (items.size() > static_cast<qsizetype>(kTrackingTracks)) throw Error("limit_exceeded", "Name at most 64 IDs");
  std::vector<std::string> result;
  for (const auto& item : items) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 128)
      throw Error("invalid_request", "Every ID must be a bounded nonempty string");
    result.push_back(item.toString().toStdString());
  }
  return result;
}

QJsonObject describe_tracking(EditorServices& editor, const QJsonObject& params) {
  const auto targets = id_array(params, "targets", false);
  const auto native = editor.automation.describe_tracking(targets);
  QJsonObject result{{"state", state(native.state)}, {"consistency", "authored_base_values"}};
  if (native.refusal) return with_tracking_refusal(result, *native.refusal, native.refused);
  QJsonArray trackers;
  for (const auto& tracker : native.trackers) trackers.append(tracker_json(tracker));
  result["trackers"] = trackers;
  result["truncated"] = native.truncated;
  return result;
}

QJsonObject tracking_samples(EditorServices& editor, const QJsonObject& params) {
  const auto native = editor.automation.tracking_samples(string(params, "tracker").toStdString(),
      string(params, "track").toStdString(), frame_of(params, "first"), frame_of(params, "last"));
  QJsonObject result{{"state", state(native.state)}, {"consistency", "authored_base_values"}};
  if (native.refusal) return with_tracking_refusal(result, *native.refusal, {});
  QJsonArray frames;
  for (const auto& f : native.frames) {
    QJsonObject entry{{"frame", f.frame},
        {"source_seconds", f.source_seconds ? QJsonValue(*f.source_seconds) : QJsonValue()},
        {"x", f.position ? QJsonValue(f.position->x) : QJsonValue()},
        {"y", f.position ? QJsonValue(f.position->y) : QJsonValue()}, {"valid", f.position.has_value()}};
    if (f.corners) {  // API-045: a surface track's corners (TL, TR, BR, BL)
      QJsonArray corners;
      for (const auto& c : *f.corners) corners.append(QJsonArray{QJsonValue(c.x), QJsonValue(c.y)});
      entry["corners"] = corners;
    }
    frames.append(entry);
  }
  result["frames"] = frames;
  return result;
}

bool tracking_method(const QString& method) {
  return method == "tracking_edit" || method == "tracking_track" || method == "tracking_camera" ||
         method == "tracking_calibrate";
}

QJsonObject tracking_edit(const QJsonObject& params, EditorServices& editor) {
  if (tracking_solve_kind(params.value("kind").toString())) return tracking_solve_edit(params, editor);
  const auto expected = state(object(params, "expected"), editor.automation.state());
  const auto native = editor.automation.edit_tracking(expected, edit_request(params));
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return with_tracking_refusal(result, *native.refusal, native.refused);
  QJsonArray created;
  for (const auto& id : native.created) created.append(text(id));
  result["status"] = "committed";
  result["committed"] = true;
  result["kind"] = params.value("kind").toString();
  result["created"] = created;
  result["message"] = text(native.message);
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}
}  // namespace vecto_desktop::automation
