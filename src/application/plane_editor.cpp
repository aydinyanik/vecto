// Shadow catcher commands of SolidCommands: creation and one-shot placement presets.
#include "vecto/core/editor_core.hpp"
#include "vecto/core/solid_commands.hpp"

#include "vecto/core/creation_commands.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_properties.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/plane_intent.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/solid_scene.hpp"
#include "vecto/core/spatial.hpp"
#include "solid/geometry/solid_geometry.hpp"
#include "spatial_pose.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <vector>

namespace vecto::core {
namespace {

bool locked(const Document& document, const Uuid& id) {
  return document.effective_lock(id, LockScope::full_branch) || document.effective_lock(id, LockScope::transform);
}

std::vector<Uuid> selected_catchers(const Document& document, const SelectionState& selection) {
  std::vector<Uuid> result;
  for (const auto& id : selection.ordered)
    if (document.planes.plane(id) && !locked(document, id)) result.push_back(id);
  return result;
}

// A face of the box: its centre, its world rotation (columns: plane X, plane Y and
// the plane's back, local +Z; the front -Z faces into the box) and its size.
struct Face final {
  SpatialPoint centre;
  std::array<SpatialPoint, 3> axes;
  double width{}, height{};
};

// Rotations follow spatial_matrix(TransformIntent): R = Rz * Ry * Rx.
//   behind: identity                       (front -Z)
//   under:  Rotation X = -90 (local Y -> -Z, local Z -> +Y; front faces up, -Y)
//   top:    Rotation X = +90 (front faces down, +Y)
//   left:   Rotation Y = -90 (local X -> +Z, local Z -> -X; front faces +X)
//   right:  Rotation Y = +90 (front faces -X)
Face catcher_face(const SpatialBox& box, CatcherPlacement placement) {
  const double dx = box.maximum.x - box.minimum.x, dy = box.maximum.y - box.minimum.y,
               dz = box.maximum.z - box.minimum.z;
  const double margin = std::max({dx, dy, dz, 1.0});
  const double cx = (box.minimum.x + box.maximum.x) / 2, cy = (box.minimum.y + box.maximum.y) / 2,
               cz = (box.minimum.z + box.maximum.z) / 2;
  switch (placement) {
    case CatcherPlacement::behind:
      return {{cx, cy, box.maximum.z}, {{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}}, dx + 2 * margin, dy + 2 * margin};
    case CatcherPlacement::under:
      return {{cx, box.maximum.y, cz}, {{{1, 0, 0}, {0, 0, -1}, {0, 1, 0}}}, dx + 2 * margin, dz + 2 * margin};
    case CatcherPlacement::top:
      return {{cx, box.minimum.y, cz}, {{{1, 0, 0}, {0, 0, 1}, {0, -1, 0}}}, dx + 2 * margin, dz + 2 * margin};
    case CatcherPlacement::left:
      return {{box.minimum.x, cy, cz}, {{{0, 0, 1}, {0, 1, 0}, {-1, 0, 0}}}, dz + 2 * margin, dy + 2 * margin};
    case CatcherPlacement::right:
      return {{box.maximum.x, cy, cz}, {{{0, 0, -1}, {0, 1, 0}, {1, 0, 0}}}, dz + 2 * margin, dy + 2 * margin};
  }
  return {};
}

double dot(SpatialPoint a, SpatialPoint b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }

struct LocalPlacement final {
  SpatialPoint position;
  double rotation{}, rotation_x{}, rotation_y{};
  double width{}, height{};
};

// The owner's local Transform that puts its plane on `face`, keeping its scale and
// origin. Everything above the owner's own matrix (parents, layout input) stays.
std::optional<LocalPlacement> local_placement(const Document& sampled, const Uuid& owner, const Face& face) {
  const auto* transform = sampled.transform_of(owner);
  const auto world = spatial_world(sampled, owner);
  if (!transform || !world) return std::nullopt;
  auto spatial = *transform;
  spatial.spatial.enabled = true;
  const auto own = inverse(spatial_matrix(*transform));
  if (!own) return std::nullopt;
  const auto parent = compose(*world, *own);
  const auto above = inverse(parent);
  if (!above) return std::nullopt;
  const auto rotation = local_rotation(*above, face.axes);
  if (!rotation) return std::nullopt;  // A sheared parent cannot hold a flat face.
  // The preset writes ordinary transform channels, which clear an exact affine
  // retained by reparenting. Solve the same channel pose that those edits apply.
  spatial.affine.reset();
  LocalPlacement result;
  result.rotation = rotation->rotation;
  result.rotation_x = rotation->rotation_x;
  result.rotation_y = rotation->rotation_y;
  // The plane's centre is the owner's local origin: position = centre + R*S*origin.
  spatial.rotation = result.rotation;
  spatial.spatial.rotation_x = result.rotation_x;
  spatial.spatial.rotation_y = result.rotation_y;
  spatial.position = {};
  spatial.spatial.position_z = 0;
  const auto centre = above->map(face.centre);
  const auto at_zero = spatial_matrix(spatial).map({0, 0, 0});
  result.position = {centre.x - at_zero.x, centre.y - at_zero.y, centre.z - at_zero.z};
  // Exact for every transform whose input space does not scale or rotate (Nulls).
  spatial.position = {result.position.x, result.position.y};
  spatial.spatial.position_z = result.position.z;
  const auto check = spatial_matrix(spatial).map({0, 0, 0});
  if (std::abs(check.x - centre.x) + std::abs(check.y - centre.y) + std::abs(check.z - centre.z) >
      1e-6 * (1 + std::abs(centre.x) + std::abs(centre.y) + std::abs(centre.z)))
    return std::nullopt;
  // Width and height are local lengths: undo the owner's own and inherited scale.
  const auto placed = compose(parent, spatial_matrix(spatial));
  const auto axis_x = spatial_direction(placed, {1, 0, 0}), axis_y = spatial_direction(placed, {0, 1, 0});
  const double scale_x = std::sqrt(dot(axis_x, axis_x)), scale_y = std::sqrt(dot(axis_y, axis_y));
  if (!(scale_x > 1e-12) || !(scale_y > 1e-12)) return std::nullopt;
  result.width = face.width / scale_x;
  result.height = face.height / scale_y;
  return result;
}

}  // namespace

ActionResult SolidCommands::create_shadow_catcher(CreationMode mode) {
  const PlaneIntent plane;
  return editor_.creation.create_node(NodeKind::group, mode, ConstraintKind::hinge, nullptr, ForceKind::directional,
                                      false, nullptr, nullptr, nullptr, false, false, &plane);
}

bool SolidCommands::can_place_shadow_catchers() const {
  return !selected_catchers(editor_.session_.document, editor_.session_.selection).empty();
}

ActionResult SolidCommands::place_shadow_catchers(CatcherPlacement placement) {
  const auto catchers = selected_catchers(editor_.session_.document, editor_.session_.selection);
  if (catchers.empty()) return {false, "Select a shadow catcher"};
  const auto& sampled = editor_.session.evaluated_document();
  const auto& scene = editor_.evaluation_.evaluator().scene();
  std::vector<Uuid> solids;
  for (const auto& id : editor_.session_.selection.ordered)
    if (sampled.solids.solid(id)) solids.push_back(id);
  struct Placed final { Uuid owner; LocalPlacement local; bool enable_spatial{}; };
  std::vector<Placed> placed;
  // Contact needs the solids' exact depth (the mesh the tracer builds); clones share
  // their path and intent, so each distinct pair is measured once.
  struct Measured final { const CanonicalPath* path; SolidIntent solid; std::optional<SolidDepthRange> range; };
  std::vector<Measured> measured;
  const SolidDepthResolver exact = [&](const CanonicalPath& path, const SolidIntent& solid) {
    const auto fields = solid::solid_geometry_fields(solid);
    const auto found = std::ranges::find_if(measured, [&](const Measured& entry) {
      return entry.path == &path && entry.solid == fields;
    });
    if (found != measured.end()) return found->range;
    measured.push_back({&path, fields, solid::solid_mesh_depth_range(path, solid)});
    return measured.back().range;
  };
  for (const auto& owner : catchers) {
    const auto* board = sampled.owning_artboard(owner);
    if (!board) return {false, "The shadow catcher has no artboard"};
    const auto box = solid_scene_bounds(scene, sampled, board->id, solids, exact);
    if (!box) return {false, "No 3D objects to place the catcher around"};
    const auto local = local_placement(sampled, owner, catcher_face(*box, placement));
    if (!local) return {false, "The catcher's parent cannot hold this placement (it is sheared or flat)"};
    const auto* transform = sampled.transform_of(owner);
    placed.push_back({owner, *local, !transform->spatial.enabled});
  }
  const Document backup = editor_.session_.document;
  std::string error;
  bool unchanged = false;
  const auto result = editor_.structural_action("Place Shadow Catcher", [&] {
    for (const auto& [owner, local, enable_spatial] : placed) {
      std::vector<PropertyEdit> transform;
      if (enable_spatial) transform.push_back({std::string(kSpatialEnabled), true});
      transform.push_back({std::string(kTransformPositionX), local.position.x});
      transform.push_back({std::string(kTransformPositionY), local.position.y});
      transform.push_back({std::string(kTransformRotation), local.rotation});
      transform.push_back({std::string(kSpatialNumbers[0].id), local.position.z});
      transform.push_back({std::string(kSpatialNumbers[1].id), local.rotation_x});
      transform.push_back({std::string(kSpatialNumbers[2].id), local.rotation_y});
      std::vector<PropertyEdit> size{{std::string(kPlaneWidth), local.width},
                                           {std::string(kPlaneHeight), local.height}};
      for (const std::vector<PropertyEdit>* edits : {&transform, &size})
        if (const auto applied = editor_.apply_edits(*edits, {owner}); !applied.ok) {
          error = applied.message;
          editor_.session_.document = backup;
          return false;
        }
    }
    unchanged = editor_.session_.document == backup;
    return !unchanged;
  });
  if (!result.ok && !error.empty()) {
    editor_.evaluate();
    return {false, error};
  }
  // Only a placement that ran and changed nothing is a successful no-op; every other
  // refusal (a closed document, an active edit transaction) stays a failure.
  if (!result.ok && unchanged) return {true, "The catcher is already in place"};
  return result;
}

}  // namespace vecto::core
