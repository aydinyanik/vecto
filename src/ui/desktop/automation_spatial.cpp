#include "automation_spatial.hpp"
#include "automation_hierarchy.hpp"
#include "automation_protocol.hpp"
#include "vecto/core/automation_spatial.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include <QtCore/QJsonArray>
#include <array>

// API-025 (docs/slices/API-025-spatial.md): spatial describe, creation and the desktop's Camera / 3D commands over
// explicit IDs.
namespace vecto_desktop::automation {
using namespace vecto::core;
namespace {
constexpr int kReceiptRefusals = 48;  // receipts stay within the 16 KiB retention reservation
constexpr std::array kKinds{"make_3d", "remove_3d", "output_camera", "place_catchers", "environment_image", "move",
                            "rotate", "scale"};
constexpr std::array kPlacements{"under", "behind", "left", "right", "top"};

bool present(const QJsonObject& o, const QString& key) { return o.contains(key) && !o.value(key).isNull(); }
template <std::size_t N>
std::size_t token(const QJsonObject& o, const QString& key, const std::array<const char*, N>& tokens) {
  if (!present(o, key)) throw Error("invalid_request", "A required kind token is missing");
  const auto value = string(o, key);
  for (std::size_t i = 0; i < N; ++i) if (value == tokens[i]) return i;
  throw Error("invalid_request", "Unknown enumeration token");
}
std::vector<std::string> ids(const QJsonObject& o, const QString& key, std::size_t limit) {
  if (!present(o, key)) return {};
  if (!o.value(key).isArray()) throw Error("invalid_request", "Expected an array of IDs");
  const auto items = o.value(key).toArray();
  if (items.size() > static_cast<qsizetype>(limit)) throw Error("limit_exceeded", "Too many IDs");
  std::vector<std::string> result;
  for (const auto& item : items) {
    if (!item.isString() || item.toString().isEmpty() || item.toString().toUtf8().size() > 128)
      throw Error("invalid_request", "Every ID must be a bounded nonempty string");
    result.push_back(item.toString().toStdString());
  }
  return result;
}
std::optional<std::string> optional_id(const QJsonObject& o, const QString& key) {
  if (!present(o, key)) return std::nullopt;
  return string(o, key).toStdString();
}
QJsonObject with_refusal(QJsonObject result, const LifecycleRefusal& refusal, const std::vector<PropertyTargetRefusal>& targets) {
  result["error"] = QJsonObject{{"code", text(refusal.code)}, {"message", text(refusal.message)}};
  QJsonArray items;
  for (const auto& item : targets) {
    if (items.size() == kReceiptRefusals) break;
    items.append(QJsonObject{{"target", text(item.target)}, {"code", text(item.code)}});
  }
  result["refused"] = items;
  result["refused_count"] = static_cast<int>(targets.size());
  return result;
}
QJsonObject point(const SpatialPoint& p) { return {{"x", p.x}, {"y", p.y}, {"z", p.z}}; }
QJsonValue optional_text(const std::optional<std::string>& value) { return value ? QJsonValue(text(*value)) : QJsonValue(); }

QJsonObject item_json(const SceneItemView& item) {
  QJsonArray roles;
  for (const auto& role : item.roles) roles.append(text(role));
  QJsonObject result{{"id", text(item.id)}, {"name", text(item.name)}, {"artboard", text(item.artboard)},
      {"parent", optional_text(item.parent)}, {"roles", roles}, {"spatial", item.spatial},
      {"local", QJsonObject{{"position", point(item.local.position)}, {"rotation", point(item.local.rotation)},
                            {"scale", point(item.local.scale)}}},
      {"artboard_origin", item.artboard_origin ? QJsonValue(point(*item.artboard_origin)) : QJsonValue()}};
  if (const auto& c = item.camera)
    result["camera"] = QJsonObject{{"projection", c->orthographic ? "orthographic" : "perspective"},
        {"focal_length_mm", c->focal_length}, {"horizontal_aperture_cm", c->horizontal_aperture},
        {"vertical_aperture_cm", c->vertical_aperture}, {"orthographic_height", c->orthographic_height},
        {"near_clip_cm", c->near_clip}, {"far_clip_cm", c->far_clip}, {"depth_of_field", c->depth_of_field},
        {"focus_distance_cm", c->focus_distance}, {"f_stop", c->f_stop},
        {"bokeh", c->aperture_bokeh ? "aperture" : "gaussian"}, {"aperture_blades", c->aperture_blades},
        {"blade_curvature", c->blade_curvature}, {"aperture_rotation", c->aperture_rotation},
        {"aperture_aspect", c->aperture_aspect}};
  if (const auto& l = item.light)
    result["area_light"] = QJsonObject{{"power", (*l)[0]}, {"width", (*l)[1]}, {"height", (*l)[2]},
                                       {"spread", (*l)[3]}, {"scrim", item.light_scrim}};
  if (const auto& p = item.catcher)
    result["shadow_catcher"] = QJsonObject{{"width", (*p)[0]}, {"height", (*p)[1]}, {"opacity", (*p)[2]},
                                           {"shadows_on_transparent", item.catcher_transparent}};
  if (item.environment)
    result["layer_3d"] = QJsonObject{{"environment", text(*item.environment)},
        {"environment_image", optional_text(item.environment_image)}, {"samples", item.samples}};
  if (item.perspective_mode)
    result["perspective"] = QJsonObject{{"mode", text(*item.perspective_mode)},
                                        {"orientation", text(*item.perspective_orientation)}};
  if (item.solid_mode) result["solid"] = QJsonObject{{"mode", text(*item.solid_mode)}, {"depth", item.solid_depth}};
  return result;
}

SceneEditRequest scene_request(const QJsonObject& params) {
  SceneEditRequest request;
  request.kind = static_cast<SceneEditKind>(token(params, "kind", kKinds));
  switch (request.kind) {
    case SceneEditKind::make_3d:
    case SceneEditKind::remove_3d:
      request.targets = ids(params, "targets", kSceneTargets);
      break;
    case SceneEditKind::output_camera:
      if (!params.contains("camera")) throw Error("invalid_request", "Name a camera, or null for the implicit front camera");
      request.camera = optional_id(params, "camera");
      request.artboard = optional_id(params, "artboard");
      break;
    case SceneEditKind::place_catchers:
      request.targets = ids(params, "catchers", kSceneTargets);
      request.around = ids(params, "around", kSceneTargets);
      request.placement = static_cast<CatcherPlacement>(token(params, "placement", kPlacements));
      break;
    case SceneEditKind::environment_image:
      if (!params.contains("image")) throw Error("invalid_request", "Name an image, or null to clear it");
      request.targets = ids(params, "layers", kSceneTargets);
      request.image = optional_id(params, "image");
      break;
    case SceneEditKind::move: {
      request.targets = ids(params, "targets", kSceneTargets);
      const auto delta = object(params, "delta");
      request.delta = {present(delta, "x") ? number(delta, "x") : 0.0, present(delta, "y") ? number(delta, "y") : 0.0,
                       present(delta, "z") ? number(delta, "z") : 0.0};
      break;
    }
    case SceneEditKind::rotate:
    case SceneEditKind::scale: {
      // Missing components: 0 for a point or axis, 1 for a scale factor.
      const auto point = [&](const QString& key, double fallback) {
        const auto value = object(params, key);
        return SpatialPoint{present(value, "x") ? number(value, "x") : fallback,
                            present(value, "y") ? number(value, "y") : fallback,
                            present(value, "z") ? number(value, "z") : fallback};
      };
      request.targets = ids(params, "targets", kSceneTargets);
      if (present(params, "pivot")) request.pivot = point("pivot", 0.0);
      if (request.kind == SceneEditKind::rotate) {
        request.axis = point("axis", 0.0);
        request.degrees = number(params, "degrees");
      } else {
        request.factors = point("factors", 1.0);
      }
      break;
    }
  }
  return request;
}
}  // namespace

QJsonObject describe_scene(EditorServices& editor, const QJsonObject& params) {
  const auto targets = ids(params, "targets", kSceneTargets);
  const auto boards = ids(params, "artboards", kSceneArtboards);
  const auto native = editor.automation.describe_scene(targets, boards);
  QJsonObject result{{"state", state(native.state)}, {"consistency", "authored_base_values"}};
  if (native.refusal) return with_refusal(result, *native.refusal, native.refused);
  QJsonArray artboards, items;
  for (const auto& b : native.artboards)
    artboards.append(QJsonObject{{"id", text(b.id)}, {"name", text(b.name)}, {"active", b.active},
                                 {"output_camera", optional_text(b.output_camera)}});
  for (const auto& item : native.items) items.append(item_json(item));
  result["artboards"] = artboards;
  result["items"] = items;
  result["truncated"] = native.truncated;
  return result;
}

bool scene_method(const QString& method) { return method == "scene_create" || method == "scene_edit"; }

QJsonObject scene_mutation(const QString& method, const QJsonObject& params, EditorServices& editor) {
  const auto expected = state(object(params, "expected"), editor.automation.state());
  if (method == "scene_create") {
    auto request = creation_context(params, 4);
    request.kind = string(params, "kind").toStdString();
    return hierarchy_receipt(editor.automation.create_scene_object(expected, request), editor);
  }
  const auto request = scene_request(params);
  const auto native = editor.automation.edit_scene(expected, request);
  QJsonObject result{{"state", state(native.state)}, {"dirty", editor.session.dirty()}};
  if (native.refusal) return with_refusal(result, *native.refusal, native.refused);
  result["status"] = "committed"; result["committed"] = true;
  result["kind"] = kKinds[static_cast<std::size_t>(request.kind)];
  result["history"] = QJsonObject{{"recorded", native.history_recorded},
      {"label", native.history_recorded ? QJsonValue(text(native.label)) : QJsonValue()}, {"stack", "document_undo"}};
  return result;
}
}  // namespace vecto_desktop::automation
