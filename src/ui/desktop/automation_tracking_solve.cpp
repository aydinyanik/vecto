#include "automation_protocol.hpp"
#include "automation_tracking_json.hpp"
#include "vecto/core/automation_tracking_solve.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QJsonArray>
#include <algorithm>
#include <array>
#include <cmath>

// API-045 (docs/slices/API-045-tracking-solve.md): `tracking_solve` (a tracker's analysis inputs and accepted camera
// solve) and the `tracking_edit` kinds for solve settings, lens, masks, surfaces, pins, scene alignment, placement and
// solve repair (one native TrackingCommands command each).
namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
constexpr std::array kSolveKinds{"solve_settings", "lens", "add_masks", "set_mask_shape", "mask_mode", "move_mask",
    "remove_masks", "holdout", "add_surface", "key_surfaces", "surface_settings", "surface_region", "pin_surface",
    "snap_surface", "stabilize_perspective", "scene_ground", "scene_directions", "scene_origin", "known_distance",
    "scene_distance", "reset_scene", "place_in_scene", "clean_up", "disable_observations", "make_manual",
    "delete_automatic", "dense_cloud_settings", "scene_layer"};

QJsonArray xy(const Point& p) { return {p.x, p.y}; }
QJsonArray triple(const std::array<double, 3>& v) { return {v[0], v[1], v[2]}; }
QJsonArray polygon(const std::vector<Point>& points) {
  QJsonArray items;
  for (const auto& p : points) items.append(xy(p));
  return items;
}
Point point_of(const QJsonValue& v) {
  const auto pair = v.toArray();
  if (!v.isArray() || pair.size() != 2 || !pair[0].isDouble() || !pair[1].isDouble())
    throw Error("invalid_request", "A point is [x, y]");
  return {pair[0].toDouble(), pair[1].toDouble()};
}
std::vector<Point> points_of(const QJsonValue& v, qsizetype limit) {
  if (!v.isArray()) throw Error("invalid_request", "Expected an array of [x, y] points");
  const auto items = v.toArray();
  if (items.size() > limit) throw Error("limit_exceeded", "Too many points");
  std::vector<Point> points;
  for (const auto& item : items) points.push_back(point_of(item));
  return points;
}
QJsonObject lens_json(const TrackingLens& l) {
  return {{"known", l.known}, {"model", text(lens_model_id(l.model))}, {"focal", l.focal}, {"center_x", l.center.x},
          {"center_y", l.center.y}, {"k1", l.k1}, {"k2", l.k2}, {"k3", l.k3}, {"p1", l.p1}, {"p2", l.p2},
          {"aspect", l.aspect}, {"skew", l.skew}};
}
QJsonObject diagnostics_json(const CameraSolveDiagnostics& d) {
  return {{"rms", d.rms}, {"median", d.median}, {"p95", d.p95}, {"frames", static_cast<qint64>(d.frames)},
          {"solved_frames", static_cast<qint64>(d.solved_frames)}, {"tracks", static_cast<qint64>(d.tracks)},
          {"landmarks", static_cast<qint64>(d.landmarks)}, {"erratic", static_cast<qint64>(d.erratic)},
          {"rejected", static_cast<qint64>(d.rejected)}, {"observations", static_cast<qint64>(d.observations)},
          {"inliers", static_cast<qint64>(d.inliers)}, {"coverage_mean", d.coverage_mean}, {"coverage_min", d.coverage_min},
          {"angle_median", d.angle_median}, {"parallax", d.parallax}, {"focal_released", d.focal_released},
          {"k1_released", d.k1_released}, {"k2_released", d.k2_released}, {"focal_sigma", d.focal_sigma},
          {"rolling_shutter_suspected", d.suspected}, {"seconds", d.seconds}};
}
QJsonValue id_or_null(const Uuid& id) { return id.empty() ? QJsonValue() : QJsonValue(text(id.text())); }
}  // namespace

bool tracking_solve_kind(const QString& kind) {
  return std::ranges::any_of(kSolveKinds, [&](const char* k) { return kind == k; });
}

QJsonObject tracking_solve_edit(const QJsonObject& params, EditorServices& editor) {
  const auto expected = state(object(params, "expected"), editor.automation.state());
  const auto token = string(params, "kind");
  TrackingSolveEditRequest request;
  request.kind = static_cast<TrackingSolveEditKind>(
      std::ranges::find_if(kSolveKinds, [&](const char* k) { return token == k; }) - kSolveKinds.begin());
  request.tracker = string(params, "tracker").toStdString();
  request.tracks = id_array(params, "tracks", false);
  request.targets = id_array(params, "targets", false);
  if (params.contains("indices")) {
    if (!params.value("indices").isArray()) throw Error("invalid_request", "indices is an array of mask indices");
    const auto items = params.value("indices").toArray();
    if (items.size() > 32) throw Error("limit_exceeded", "Name at most 32 masks");
    for (const auto& item : items) {
      const auto v = item.toDouble(-1);
      if (!item.isDouble() || !std::isfinite(v) || std::floor(v) != v || v < -0x1p63 || v >= 0x1p63)
        throw Error("invalid_request", "Mask indices are signed 64-bit integers");
      request.indices.push_back(static_cast<std::int64_t>(v));
    }
  }
  if (params.contains("frame")) request.frame = frame_of(params, "frame");
  if (params.contains("corners")) {
    if (!params.value("corners").isArray()) throw Error("invalid_request", "corners is an array of quads");
    const auto quads = params.value("corners").toArray();
    if (quads.size() > static_cast<qsizetype>(kTrackingTracks)) throw Error("limit_exceeded", "Name at most 64 quads");
    for (const auto& quad : quads) {
      const auto points = points_of(quad, 4);
      if (points.size() != 4) throw Error("invalid_request", "A quad is four [x, y] corners (TL, TR, BR, BL)");
      request.corners.push_back({points[0], points[1], points[2], points[3]});
    }
  }
  if (params.contains("region")) request.region = points_of(params.value("region"), kTrackingSurfaceVertices);
  if (params.contains("exclusion")) request.exclusion = points_of(params.value("exclusion"), kTrackingSurfaceVertices);
  if (params.contains("x") || params.contains("y")) request.position = Point{number(params, "x"), number(params, "y")};
  if (params.contains("values")) {
    if (!params.value("values").isObject()) throw Error("invalid_request", "values is an object of name: value");
    const auto values = params.value("values").toObject();
    if (values.size() > 16) throw Error("limit_exceeded", "Name at most 16 values");
    for (auto it = values.begin(); it != values.end(); ++it) {
      if (it.key().toUtf8().size() > 128) throw Error("invalid_request", "Value names have at most 128 bytes");
      const auto v = it.value();
      PropertyValue value;
      if (v.isBool()) value = v.toBool();
      else if (v.isDouble()) value = v.toDouble();
      else if (v.isString() && v.toString().size() <= 64) value = v.toString().toStdString();
      else throw Error("invalid_request", "A value is a number, Boolean or short string");
      request.values.emplace_back(it.key().toStdString(), std::move(value));
    }
  }
  const auto native = editor.automation.edit_tracking_solve(expected, request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return with_tracking_refusal(result, *native.refusal, native.refused);
  QJsonArray created;
  for (const auto& id : native.created) created.append(text(id));
  result["status"] = "committed";
  result["committed"] = true;
  result["kind"] = token;
  result["created"] = created;
  result["message"] = text(native.message);
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}

QJsonObject describe_tracking_solve(EditorServices& editor, const QJsonObject& params) {
  const auto offset = [&](const char* key) -> std::size_t {
    if (!params.contains(key)) return 0;
    const auto v = number(params, key);
    if (v < 0 || std::floor(v) != v || v > 1e9) throw Error("invalid_request", "Offsets are non-negative integers");
    return static_cast<std::size_t>(v);
  };
  const auto native = editor.automation.describe_tracking_solve(string(params, "tracker").toStdString(),
                                                                offset("cameras_from"), offset("landmarks_from"));
  QJsonObject result{{"state", state(native.state)}, {"consistency", "authored_base_values"}};
  if (native.refusal) return with_tracking_refusal(result, *native.refusal, {});
  QJsonArray masks;
  for (std::size_t i = 0; i < native.masks.size(); ++i)
    masks.append(QJsonObject{{"index", static_cast<qint64>(i)},
                             {"shape", native.masks[i].first.empty() ? QJsonValue() : QJsonValue(text(native.masks[i].first))},
                             {"mode", text(native.masks[i].second)}});
  QJsonArray surfaces;
  for (const auto& s : native.surfaces)
    surfaces.append(QJsonObject{{"track", text(s.track)}, {"name", text(s.name)}, {"model", text(s.model)},
                                {"region", polygon(s.region)}, {"exclusion", polygon(s.exclusion)}});
  const auto& scene = native.scene;
  constexpr std::array kOrientations{"none", "ground", "directions"};
  result["tracker"] = text(native.tracker);
  result["settings"] = QJsonObject{{"mode", text(camera_solve_mode_name(native.settings.mode))},
                                   {"features", native.settings.features},
                                   {"estimate_distortion", native.settings.estimate_distortion},
                                   {"auto_masks", text(tracking_auto_masks_name(native.auto_masks))},
                                   {"auto_masks_unavailable", native.auto_masks_unavailable.empty()
                                        ? QJsonValue() : QJsonValue(text(native.auto_masks_unavailable))}};
  // TRACK-005: the Dense Point Cloud job's settings and whether it runs (or waits for its placement).
  result["dense_cloud"] = QJsonObject{{"density", text(dense_cloud_density_name(native.dense.density))},
                                      {"min_angle", native.dense.min_angle},
                                      {"running", native.dense_running}};
  result["lens"] = lens_json(native.lens);
  result["masks"] = masks;
  result["surfaces"] = surfaces;
  result["scene"] = QJsonObject{{"orientation", kOrientations[std::min<std::size_t>(std::size_t(scene.orientation), 2)]},
      {"origin", id_or_null(scene.origin)}, {"axis", id_or_null(scene.axis)}, {"plane", id_or_null(scene.plane)},
      {"distance_a", id_or_null(scene.distance_a)}, {"distance_b", id_or_null(scene.distance_b)},
      {"distance", scene.distance}, {"status", text(native.scene_status)}};
  result["solve_status"] = text(native.solve_status);
  result["solved_camera"] = native.solved_camera.empty() ? QJsonValue() : QJsonValue(text(native.solved_camera));
  result["layer_3d"] = native.layer_3d.empty() ? QJsonValue() : QJsonValue(text(native.layer_3d));
  result["running"] = native.running;
  result["truncated"] = native.truncated;
  if (!native.solve) {
    result["solve"] = QJsonValue();
    return result;
  }
  const auto& s = *native.solve;
  QJsonArray cameras, landmarks;
  for (const auto& c : s.cameras)
    cameras.append(QJsonObject{{"pts", static_cast<qint64>(c.pts)}, {"frame", c.frame < 0 ? QJsonValue() : QJsonValue(c.frame)},
        {"center", triple(c.center)}, {"rotation", QJsonArray{c.rotation[0], c.rotation[1], c.rotation[2], c.rotation[3]}},
        {"error", c.error}, {"coverage", c.coverage}, {"observations", static_cast<qint64>(c.observations)}});
  for (const auto& l : s.landmarks)
    landmarks.append(QJsonObject{{"track", text(l.track)}, {"name", text(l.name)}, {"state", text(l.state)},
        {"position", triple(l.position)}, {"error", l.error}, {"max_error", l.max_error}, {"manual", l.manual}});
  result["solve"] = QJsonObject{{"revision", static_cast<qint64>(s.revision)}, {"outcome", text(s.outcome)},
      {"mode", text(s.mode)}, {"outdated", s.outdated}, {"refined", s.refined}, {"message", text(s.message)},
      {"lens", lens_json(s.lens)}, {"lens_supplied", s.lens_supplied}, {"scene_scale", s.scene_scale},
      {"scene_origin", triple(s.scene_origin)}, {"unsolved", static_cast<qint64>(s.unsolved)},
      {"camera_count", static_cast<qint64>(s.camera_count)}, {"landmark_count", static_cast<qint64>(s.landmark_count)},
      {"diagnostics", diagnostics_json(s.diagnostics)}, {"cameras", cameras}, {"landmarks", landmarks}};
  return result;
}
}  // namespace vecto_desktop::automation
