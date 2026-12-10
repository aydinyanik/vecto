#include "vecto/core/automation_spatial.hpp"
#include "vecto/core/area_light_intent.hpp"
#include "vecto/core/camera_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_core.hpp"
#include "vecto/core/layer_3d_intent.hpp"
#include "vecto/core/perspective_commands.hpp"
#include "vecto/core/perspective_intent.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/solid_commands.hpp"
#include "vecto/core/solid_intent.hpp"
#include "vecto/core/spatial_viewport.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <unordered_map>

// API-025 (docs/slices/API-025-spatial.md): the desktop's Camera / 3D and Perspective commands over explicit IDs.
// Make 3D, Remove 3D, catcher placement and the environment image act on the selection: the explicit IDs become that
// context for one command and the caller's selection is restored, also in the recorded undo step (API-023's
// pattern). Move in 3D captures its explicit targets in a target transaction; the output camera names its camera.
namespace vecto::core {
namespace {
using Refusal = std::optional<LifecycleRefusal>;
using Nodes = std::unordered_map<std::string_view, Uuid>;
LifecycleRefusal refuse(std::string code, std::string message) { return {std::move(code), std::move(message)}; }

Nodes node_index(const Document& document) {
  Nodes nodes;  // untrusted text is never interned
  for (const auto& id : document.visible_order()) nodes.emplace(id.text(), id);
  return nodes;
}
std::vector<Uuid> resolve(const Nodes& nodes, std::span<const std::string> names, std::vector<PropertyTargetRefusal>& refused) {
  std::vector<Uuid> ids;
  for (const auto& name : names) {
    const auto found = nodes.find(name);
    if (found == nodes.end()) refused.push_back({name, {}, "not_found"});
    else if (std::ranges::find(ids, found->second) != ids.end()) refused.push_back({name, {}, "duplicate"});
    else ids.push_back(found->second);
  }
  return ids;
}
bool locked(const Document& document, const Uuid& id) {
  return document.effective_lock(id, LockScope::full_branch) || document.effective_lock(id, LockScope::transform);
}
const ArtboardIntent* find_board(const Document& document, std::string_view id) {
  const auto& boards = document.artboards();
  const auto found = std::ranges::find_if(boards, [&](const ArtboardIntent& b) { return b.id.text() == id; });
  return found == boards.end() ? nullptr : &*found;
}
const char* perspective_mode(PerspectiveMode mode) {
  switch (mode) {
    case PerspectiveMode::one_point: return "one-point";
    case PerspectiveMode::two_point: return "two-point";
    case PerspectiveMode::three_point: return "three-point";
  }
  return "two-point";
}
const char* perspective_orientation(PerspectiveOrientation orientation) {
  switch (orientation) {
    case PerspectiveOrientation::xy: return "XY";
    case PerspectiveOrientation::zy: return "ZY";
    case PerspectiveOrientation::xz: return "XZ";
  }
  return "XY";
}
const char* perspective_role(PerspectiveRole role) {
  switch (role) {
    case PerspectiveRole::grid: return "perspective_grid";
    case PerspectiveRole::plane: return "perspective_plane";
    case PerspectiveRole::assembly: return "perspective_assembly";
  }
  return "perspective_grid";
}

// Roles and summaries of one node; false when it is not spatial (no 3D switch and no spatial role) and not `explicit_`.
bool describe_item(const Document& document, const ArtboardIntent& board, const Uuid& id, bool explicit_, SceneItemView& view) {
  const auto* transform = document.transform_of(id);
  const auto* group = document.find_group(id);
  if (document.layers_3d.find(id)) view.roles.emplace_back("layer_3d");
  if (camera_of(document, id)) view.roles.emplace_back("camera");
  if (board.output_camera == id) view.roles.emplace_back("output_camera");
  if (document.area_lights.area_light(id)) view.roles.emplace_back("area_light");
  if (document.planes.plane(id)) view.roles.emplace_back("shadow_catcher");
  if (group && group->perspective) view.roles.emplace_back(perspective_role(group->perspective->role));
  if (document.solids.solid(id)) view.roles.emplace_back("solid");
  view.spatial = transform && transform->spatial.enabled;
  if (view.roles.empty() && !view.spatial && !explicit_) return false;
  view.id = id.text();
  view.name = document.name_of(id);
  view.artboard = board.id.text();
  if (const auto parent = document.parent_of(id)) view.parent = std::string(parent->text());
  if (transform) {
    const auto& s = transform->spatial;
    view.local = {{transform->position.x, transform->position.y, s.position_z},
                  {s.rotation_x, s.rotation_y, transform->rotation},
                  {transform->scale.x, transform->scale.y, s.scale_z}};
  }
  if (const auto world = spatial_world(document, id)) view.artboard_origin = world->map({});
  if (const auto* lens = camera_of(document, id))
    view.camera = SceneCameraView{lens->projection == CameraProjection::orthographic, lens->depth_of_field,
                                  lens->focal_length, lens->horizontal_aperture, lens->vertical_aperture,
                                  lens->orthographic_height, lens->near_clip, lens->far_clip, lens->focus_distance,
                                  lens->f_stop, lens->bokeh == CameraBokeh::aperture, lens->aperture_blades,
                                  lens->blade_curvature, lens->aperture_rotation, lens->aperture_aspect};
  if (const auto* light = document.area_lights.area_light(id)) {
    view.light = std::array{light->power, light->width, light->height, light->spread};
    view.light_scrim = light->scrim;
  }
  if (const auto* plane = document.planes.plane(id)) {
    view.catcher = std::array{plane->width, plane->height, plane->opacity};
    view.catcher_transparent = plane->shadows_on_transparent;
  }
  if (const auto* settings = document.layers_3d.find(id)) {
    view.environment = std::string(environment_source_name(settings->environment));
    if (settings->environment_image) view.environment_image = std::string(settings->environment_image->text());
    view.samples = settings->samples;
  }
  if (group && group->perspective) {
    view.perspective_mode = perspective_mode(group->perspective->mode);
    view.perspective_orientation = perspective_orientation(group->perspective->orientation);
  }
  if (const auto* solid = document.solids.solid(id)) {
    view.solid_mode = solid->mode == SolidMode::inflate ? "inflate" : "extrude";
    view.solid_depth = solid->depth;
  }
  return true;
}
}  // namespace

SceneDescribeResult AutomationCommands::describe_scene(std::span<const std::string> targets,
                                                       std::span<const std::string> artboards) const {
  SceneDescribeResult result;
  result.state = state();
  const auto& session = editor_.session_;
  if (!session.document_open) { result.refusal = refuse("document_closed", "No document is open"); return result; }
  if (targets.size() > kSceneTargets) { result.refusal = refuse("limit_exceeded", "Describe at most 64 targets"); return result; }
  if (artboards.size() > kSceneArtboards) { result.refusal = refuse("limit_exceeded", "Describe at most 16 artboards"); return result; }
  if (!targets.empty() && !artboards.empty()) {
    result.refusal = refuse("invalid_request", "Name targets or artboards, not both");
    return result;
  }
  const auto& document = session.document;
  std::vector<const ArtboardIntent*> boards;
  const auto add_board = [&](const ArtboardIntent* board) {
    if (board && std::ranges::find(boards, board) == boards.end()) boards.push_back(board);
  };
  std::vector<Uuid> ids;
  if (!targets.empty()) {
    ids = resolve(node_index(document), targets, result.refused);
    for (const auto& id : ids) add_board(document.owning_artboard(id));
  } else if (artboards.empty()) {
    add_board(document.find_artboard(session.active_artboard_id));
  } else {
    for (const auto& id : artboards) {
      if (const auto* board = find_board(document, id)) add_board(board);
      else result.refused.push_back({id, {}, "not_found"});
    }
  }
  if (!result.refused.empty()) { result.refusal = refuse("refused_targets", "One or more IDs do not exist"); return result; }
  for (const auto* board : boards) {
    auto& view = result.artboards.emplace_back();
    view.id = board->id.text(); view.name = board->name; view.active = board->id == session.active_artboard_id;
    if (board->output_camera) view.output_camera = std::string(board->output_camera->text());
  }
  if (targets.empty())
    for (const auto& id : document.visible_order()) {
      const auto* board = document.owning_artboard(id);
      if (board && std::ranges::find(boards, board) != boards.end()) ids.push_back(id);
    }
  for (const auto& id : ids) {
    const auto* board = document.owning_artboard(id);
    if (!board) continue;
    SceneItemView view;
    if (!describe_item(document, *board, id, !targets.empty(), view)) continue;
    if (result.items.size() == kSceneDescribedItems) { result.truncated = true; break; }
    result.items.push_back(std::move(view));
  }
  return result;
}

HierarchyReceipt AutomationCommands::create_scene_object(const AutomationState& expected, const CreateRequest& request) {
  const auto& kind = request.kind;
  bool wraps = false;
  std::function<ActionResult(CreationMode)> run;
  if (kind == "camera") run = [&](CreationMode mode) { return editor_.cameras.create_camera(mode); };
  else if (kind == "area_light") run = [&](CreationMode mode) { return editor_.solids.create_area_light(mode); };
  else if (kind == "shadow_catcher") run = [&](CreationMode mode) { return editor_.solids.create_shadow_catcher(mode); };
  else if (kind == "perspective_grid") run = [&](CreationMode mode) { return editor_.perspective.create_perspective_grid(mode); };
  else if (kind == "perspective_plane") run = [&](CreationMode mode) { return editor_.perspective.create_perspective_plane(mode); };
  else if (kind == "perspective_assembly") run = [&](CreationMode mode) { return editor_.perspective.create_perspective_assembly(mode); };
  wraps = kind.starts_with("perspective_");
  return create_in_context(expected, request, wraps, run);
}

SceneEditReceipt AutomationCommands::edit_scene(const AutomationState& expected, const SceneEditRequest& request) {
  auto& session = editor_.session_;
  SceneEditReceipt receipt;
  const auto finish = [&](Refusal refusal = std::nullopt) {
    receipt.refusal = std::move(refusal);
    receipt.state = state();
    return receipt;
  };
  if (auto refusal = edit_precondition(expected)) return finish(std::move(refusal));
  const auto kind = request.kind;
  const auto& document = session.document;
  const auto nodes = node_index(document);
  const auto per_target = [&](const Uuid& id, const char* code) { receipt.refused.push_back({std::string(id.text()), {}, code}); };
  const bool needs_targets = kind != SceneEditKind::output_camera;
  if (needs_targets && (request.targets.empty() || request.targets.size() > kSceneTargets))
    return finish(refuse("limit_exceeded", "Name 1 to 64 targets"));
  if (request.around.size() > kSceneTargets) return finish(refuse("limit_exceeded", "Name at most 64 objects to surround"));
  const auto ids = resolve(nodes, request.targets, receipt.refused);
  const auto around = resolve(nodes, request.around, receipt.refused);
  std::optional<Uuid> camera, image;
  const ArtboardIntent* board{};
  bool unchanged = false;
  switch (kind) {
    case SceneEditKind::make_3d:
      for (const auto& id : ids)
        if (locked(document, id)) per_target(id, "locked");
        else if (!document.solids.solid(id) && !editor_.solids.eligibility(id).empty()) per_target(id, "not_eligible");
      break;
    case SceneEditKind::remove_3d:
      for (const auto& id : ids)
        if (!document.solids.solid(id)) per_target(id, "not_applicable");
        else if (locked(document, id)) per_target(id, "locked");
      break;
    case SceneEditKind::output_camera:
      if (!ids.empty() || !around.empty()) return finish(refuse("invalid_request", "Name a camera or null"));
      if (request.camera) {
        const auto found = nodes.find(*request.camera);
        if (found == nodes.end()) { receipt.refused.push_back({*request.camera, {}, "not_found"}); break; }
        if (!camera_of(document, found->second)) { per_target(found->second, "not_camera"); break; }
        camera = found->second;
        board = document.owning_artboard(*camera);
        if (!board || (request.artboard && board->id.text() != *request.artboard))
          return finish(refuse("invalid_request", "The camera does not belong to that artboard"));
      } else {
        board = request.artboard ? find_board(document, *request.artboard) : document.find_artboard(session.active_artboard_id);
        if (!board) return finish(refuse("not_found", "The artboard does not exist"));
        if (board->id != session.active_artboard_id)
          return finish(refuse("not_applicable", "Use Implicit Front Output Camera acts on the active artboard; activate it first"));
      }
      unchanged = board->output_camera == camera;
      break;
    case SceneEditKind::place_catchers:
      for (const auto& id : ids)
        if (!document.planes.plane(id)) per_target(id, "not_catcher");
        else if (locked(document, id)) per_target(id, "locked");
      for (const auto& id : around)
        if (!document.solids.solid(id)) per_target(id, "not_solid");
      break;
    case SceneEditKind::environment_image:
      for (const auto& id : ids)
        if (!document.layers_3d.find(id)) per_target(id, "not_layer_3d");
        else if (locked(document, id)) per_target(id, "locked");
      if (request.image) {
        const auto found = nodes.find(*request.image);
        if (found == nodes.end() || !document.raster.find_image(found->second))
          return finish(refuse("not_found", "The environment image must be an image of the document"));
        image = found->second;
      }
      break;
    case SceneEditKind::move:
      if (!std::isfinite(request.delta.x) || !std::isfinite(request.delta.y) || !std::isfinite(request.delta.z))
        return finish(refuse("out_of_range", "The 3D move must be finite"));
      for (const auto& id : ids)
        if (locked(document, id)) per_target(id, "locked");
      break;
    case SceneEditKind::rotate:
    case SceneEditKind::scale: {
      const auto finite = [](SpatialPoint p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); };
      if (request.pivot && !finite(*request.pivot)) return finish(refuse("out_of_range", "The pivot must be finite"));
      if (kind == SceneEditKind::rotate &&
          (!finite(request.axis) || !std::isfinite(request.degrees) || std::abs(request.degrees) > 36000 ||
           std::hypot(request.axis.x, request.axis.y, request.axis.z) < 1e-9))
        return finish(refuse("out_of_range", "Rotate needs a nonzero axis and at most 36000 degrees"));
      if (kind == SceneEditKind::scale &&
          (!finite(request.factors) || request.factors.x <= 0 || request.factors.y <= 0 || request.factors.z <= 0))
        return finish(refuse("out_of_range", "Scale factors must be positive"));
      for (const auto& id : ids)
        if (locked(document, id)) per_target(id, "locked");
        else if (!spatial_world(document, id)) per_target(id, "not_applicable");
      break;
    }
  }
  if (!receipt.refused.empty())
    return finish(refuse("refused_targets", "One or more targets cannot be used; nothing changed"));
  if (unchanged) { receipt.committed = true; return finish(); }

  // The explicit IDs become the command's context; the caller's selection is restored below.
  const auto caller = session.selection;
  const auto history = session.history_revision;
  const auto context = [&](std::vector<Uuid> context_ids) {
    session.selection.ordered = std::move(context_ids);
    session.selection.primary = session.selection.ordered.front();
    session.selection.range_anchor = session.selection.primary;
    session.selection.view_nodes.clear();
  };
  ActionResult result{true, {}};
  switch (kind) {
    case SceneEditKind::make_3d: context(ids); result = editor_.solids.make_3d(); break;
    case SceneEditKind::remove_3d: context(ids); result = editor_.solids.remove_3d(); break;
    case SceneEditKind::output_camera: result = editor_.cameras.make_output_camera(camera); break;
    case SceneEditKind::place_catchers: {
      auto selection = ids;
      selection.insert(selection.end(), around.begin(), around.end());
      context(std::move(selection));
      result = editor_.solids.place_shadow_catchers(request.placement);
      break;
    }
    case SceneEditKind::environment_image: context(ids); result = editor_.solids.set_environment_image(image); break;
    case SceneEditKind::move:
      result = editor_.session.begin_target_transaction("Move in 3D", ids);
      if (result.ok) result = editor_.cameras.stream_spatial_move(request.delta);
      if (result.ok) result = editor_.session.commit_transaction();
      else if (session.transaction) (void)editor_.session.cancel_transaction();
      break;
    case SceneEditKind::rotate:
    case SceneEditKind::scale: {
      // The gizmo's pivot: the first target's origin in artboard space.
      auto pivot = request.pivot;
      if (!pivot) {
        const auto* transform = document.transform_of(ids.front());
        const auto world = spatial_world(document, ids.front());
        if (transform && world)
          pivot = world->map({transform->origin.x, transform->origin.y,
                              transform->spatial.enabled ? transform->spatial.origin_z : 0.0});
      }
      result = pivot ? editor_.session.begin_target_transaction(kind == SceneEditKind::rotate ? "Rotate in 3D" : "Scale in 3D", ids)
                     : ActionResult{false, "The first target has no 3D placement"};
      if (kind == SceneEditKind::rotate) {
        // Streamed in turns of at most 90 degrees, as a drag would, so whole turns survive (400, not 40).
        constexpr double radians = std::numbers::pi / 180;
        const int steps = std::max(1, static_cast<int>(std::ceil(std::abs(request.degrees) / 90)));
        for (int step = 1; result.ok && step <= steps; ++step)
          result = editor_.cameras.stream_spatial_transform(
              *pivot, spatial_axis_rotation(request.axis, request.degrees * step / steps * radians));
      } else if (result.ok) {
        SpatialMatrix linear;
        linear.m[0] = request.factors.x;
        linear.m[5] = request.factors.y;
        linear.m[10] = request.factors.z;
        result = editor_.cameras.stream_spatial_transform(*pivot, linear);
      }
      if (result.ok) result = editor_.session.commit_transaction();
      else if (session.transaction) (void)editor_.session.cancel_transaction();
      break;
    }
  }
  const bool recorded = result.ok && session.history_revision != history;
  session.selection = caller;
  if (!result.ok) return finish(refuse("operation_failed", result.message));
  if (recorded && !session.undo.empty()) {
    auto& entry = session.undo.back();
    entry.before.selection = caller;
    entry.after.selection = caller;
  }
  receipt.committed = true;
  receipt.history_recorded = recorded;
  if (recorded) receipt.label = std::string(editor_.session.undo_label());
  return finish();
}

}  // namespace vecto::core
