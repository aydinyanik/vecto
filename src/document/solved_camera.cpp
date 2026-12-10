#include "vecto/core/solved_camera.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/document_intents.hpp"
#include "vecto/core/node_graph.hpp"
#include "vecto/core/node_graph_tag_properties.hpp"
#include <algorithm>
#include <cmath>
#include "vecto/core/property_graph_node_kind.hpp"

namespace vecto::core {
namespace {
using K = PropertyGraphNodeKind;
PropertyGraphNode make_node(K kind, Point position) {
  PropertyGraphNode node; node.id = make_uuid_v7(); node.kind = kind; node.position = position;
  node.input_values = graph_input_defaults(kind);
  node.inputs.resize(std::max(node.inputs.size(), graph_node_type(kind)->input_count));
  node.input_outputs.resize(node.inputs.size());
  return node;
}
void connect(PropertyGraphNode& to, std::size_t port, const PropertyGraphNode& from, std::string socket = {}) {
  if (to.inputs.size() <= port) to.inputs.resize(port + 1);
  to.input_outputs.resize(to.inputs.size());
  to.inputs[port] = from.id; to.input_outputs[port] = std::move(socket);
}
} // namespace

std::vector<GraphWriteProperty> graph_solved_camera_outputs() {
  using T = AnimationValueType;
  constexpr double limit = 1e8;
  const std::string group = "Solved Camera";
  return {{"position_x", "Position X", -limit, limit, T::number, {}, group},
          {"position_y", "Position Y", -limit, limit, T::number, {}, group},
          {"position_z", "Position Z", -limit, limit, T::number, {}, group},
          {"rotation_x", "Rotation X", -limit, limit, T::number, {}, group},
          {"rotation_y", "Rotation Y", -limit, limit, T::number, {}, group},
          {"rotation_z", "Rotation Z", -limit, limit, T::number, {}, group},
          {"focal_length", "Focal Length · mm", .1, 1e5, T::number, {}, group},
          {"shift_x", "Shift X · cm", -1e4, 1e4, T::number, {}, group},
          {"shift_y", "Shift Y · cm", -1e4, 1e4, T::number, {}, group},
          {std::string(kSolvedCameraLensModel), "Lens Model", 0, 0, T::text, {}, group},
          {"k1", "K1", -kLensRadialLimit, kLensRadialLimit, T::number, {}, group},
          {"k2", "K2", -kLensRadialLimit, kLensRadialLimit, T::number, {}, group},
          {"k3", "K3", -kLensRadialLimit, kLensRadialLimit, T::number, {}, group},
          {"p1", "P1", -kLensTangentialLimit, kLensTangentialLimit, T::number, {}, group},
          {"p2", "P2", -kLensTangentialLimit, kLensTangentialLimit, T::number, {}, group},
          {std::string(kSolvedCameraValid), "Valid", 0, 1, T::boolean, {}, group},
          {std::string(kSolvedCameraError), "Error · px", 0, limit, T::number, {}, group}};
}

std::optional<SolvedPlateMap> solved_plate_map(Point center, Point mapped_center, Point mapped_x, Point mapped_y) noexcept {
  const Point ex{mapped_x.x - mapped_center.x, mapped_x.y - mapped_center.y}, ey{mapped_y.x - mapped_center.x, mapped_y.y - mapped_center.y};
  const double scale = std::hypot(ex.x, ex.y);
  // A similarity maps (0, 1) to the 90-degree turn of (1, 0)'s image (Y down: (x, y) -> (-y, x)).
  if (!(scale > 0) || !std::isfinite(scale) || std::hypot(ey.x + ex.y, ey.y - ex.x) > 1e-6 * scale) return std::nullopt;
  SolvedPlateMap map;
  map.scale = scale; map.rotation = std::atan2(ex.y, ex.x);
  const double c = std::cos(map.rotation), s = std::sin(map.rotation);
  map.offset = {mapped_center.x - scale * (c * center.x - s * center.y), mapped_center.y - scale * (s * center.x + c * center.y)};
  return map;
}

std::optional<AffineTransform> solved_plate_placement(const Document& document, const Uuid& footage) noexcept {
  const auto* board = document.owning_artboard(footage);
  const auto world = document.world_matrix(footage);
  if (!board || !world) return std::nullopt;
  const auto board_inverse = inverse(affine_from(board->transform));
  if (!board_inverse) return std::nullopt;
  return compose(*board_inverse, *world);
}

double SolvedCameraPose::value(std::string_view socket) const noexcept {
  const std::array values{position_x, position_y, position_z, rotation_x, rotation_y, rotation_z, focal_length, shift_x, shift_y,
                          0., k1, k2, k3, p1, p2};
  for (std::size_t i = 0; i < kSolvedCameraSockets.size(); ++i) if (kSolvedCameraSockets[i] == socket) return values[i];
  return 0;
}

SpatialPoint solved_scene_point(const CameraSolve& solve, const std::array<double, 3>& world) noexcept {
  return {solve.scene_scale * world[0] + solve.scene_origin[0], solve.scene_scale * world[1] + solve.scene_origin[1],
          solve.scene_scale * world[2] + solve.scene_origin[2]};
}

void set_default_scene_frame(CameraSolve& solve, double reference_depth, const SolvedPlateMap& plate, double width, double height) noexcept {
  const double distance = plate.scale * solve.lens.focal;
  solve.scene_scale = reference_depth > 0 ? distance / reference_depth : 1;
  // The gauge camera is the solver world's origin and axes (identity at the origin), fixed by construction even when
  // the publication gate leaves its frame unsolved (WRAP-A fix #9): it becomes the front camera.
  solve.scene_origin = {width / 2, height / 2, -distance};
}

SolvedCamera solved_camera_between(const SolvedCamera& a, const SolvedCamera& b, double t) noexcept {
  SolvedCamera r = a;
  auto qb = b.rotation;
  double d = a.rotation[0] * qb[0] + a.rotation[1] * qb[1] + a.rotation[2] * qb[2] + a.rotation[3] * qb[3];
  if (d < 0) { for (auto& v : qb) v = -v; d = -d; }
  double wa = 1 - t, wb = t;
  if (d < .9995) {
    const double angle = std::acos(std::clamp(d, -1., 1.)), sine = std::sin(angle);
    wa = std::sin((1 - t) * angle) / sine; wb = std::sin(t * angle) / sine;
  }
  double n{};
  for (std::size_t i = 0; i < 4; ++i) { r.rotation[i] = wa * a.rotation[i] + wb * qb[i]; n += r.rotation[i] * r.rotation[i]; }
  n = std::sqrt(n);
  for (auto& v : r.rotation) v /= n;
  for (std::size_t i = 0; i < 3; ++i) r.center[i] = (1 - t) * a.center[i] + t * b.center[i];
  r.error = float((1 - t) * a.error + t * b.error);
  return r;
}

std::optional<SolvedCameraPose> solved_camera_pose(const CameraSolve& solve, const SceneFrame& scene, const SolvedCamera& camera,
    const SolvedPlateMap& plate, const CameraIntent& lens, double width, double height, const SpatialMatrix* parent, SpatialPoint origin,
    std::string* problem, const std::array<double, 3>* near) {
  const auto fail = [&](const char* text) -> std::optional<SolvedCameraPose> { if (problem) *problem = text; return std::nullopt; };
  if (lens.projection != CameraProjection::perspective) return fail("A Solved Camera must be a perspective camera");
  if (!(width > 0) || !(height > 0) || !valid_camera(lens)) return fail("The Solved Camera has no valid film gate or artboard");
  // World -> view: the solver's camera rotation in the aligned scene's axes (R_camera R_scene^T),
  // rolled by the footage's on-artboard rotation.
  const auto solver = solved_rotation_matrix(camera.rotation);
  std::array<double, 9> r{};
  for (std::size_t row = 0; row < 3; ++row)
    for (std::size_t col = 0; col < 3; ++col)
      for (std::size_t k = 0; k < 3; ++k) r[row * 3 + col] += solver[row * 3 + k] * scene.rotation[col * 3 + k];
  const double c = std::cos(plate.rotation), s = std::sin(plate.rotation);
  std::array<double, 9> view{};
  for (int col = 0; col < 3; ++col) {
    view[std::size_t(col)] = c * r[std::size_t(col)] - s * r[std::size_t(3 + col)];
    view[std::size_t(3 + col)] = s * r[std::size_t(col)] + c * r[std::size_t(3 + col)];
    view[std::size_t(6 + col)] = r[std::size_t(6 + col)];
  }
  const auto centre = scene_point(scene, camera.center);
  // Camera -> artboard world (rigid): the view's transpose and the scene-space centre.
  SpatialMatrix world{{view[0], view[3], view[6], centre[0], view[1], view[4], view[7], centre[1], view[2], view[5], view[8], centre[2], 0, 0, 0, 1}};
  if (parent) {
    if (!rigid(*parent)) return fail("The Solved Camera's parent must have a rigid transform (no scale or shear)");
    const auto inverse_parent = inverse(*parent);
    if (!inverse_parent) return fail("The Solved Camera's parent transform is singular");
    world = compose(*inverse_parent, world);
  }
  const auto& m = world.m;
  SolvedCameraPose pose;
  // Native X then Y then Z angles, continuous along the solve (the branch nearest the hint).
  const auto euler = solved_euler({m[0], m[1], m[2], m[4], m[5], m[6], m[8], m[9], m[10]}, near);
  pose.rotation_x = euler[0]; pose.rotation_y = euler[1]; pose.rotation_z = euler[2];
  // The native transform is T(p) R T(-origin): p = t + R origin.
  pose.position_x = m[3] + m[0] * origin.x + m[1] * origin.y + m[2] * origin.z;
  pose.position_y = m[7] + m[4] * origin.x + m[5] * origin.y + m[6] * origin.z;
  pose.position_z = m[11] + m[8] * origin.x + m[9] * origin.y + m[10] * origin.z;
  // Intrinsics in artboard pixels, then the native gate fit inverted (camera_intrinsics).
  const double focal = plate.scale * solve.lens.focal;
  const double cx = plate.scale * (c * solve.lens.center.x - s * solve.lens.center.y) + plate.offset.x;
  const double cy = plate.scale * (s * solve.lens.center.x + c * solve.lens.center.y) + plate.offset.y;
  const double squeeze = lens.lens_squeeze_ratio;
  const double aperture_y = squeeze * lens.vertical_aperture / lens.horizontal_aperture;
  double left = -(1 + lens.overscan_left) * squeeze, right = (1 + lens.overscan_right) * squeeze;
  double top = (1 + lens.overscan_top) * aperture_y, bottom = -(1 + lens.overscan_bottom) * aperture_y;
  const double aspect = width / height;
  if ((right - left) / (top - bottom) < aspect) { const double pad = ((top - bottom) * aspect - (right - left)) / 2; left -= pad; right += pad; }
  else { const double pad = ((right - left) / aspect - (top - bottom)) / 2; bottom -= pad; top += pad; }
  const double span_x = right - left, span_y = top - bottom;
  pose.focal_length = lens.horizontal_aperture * 10 * span_x * focal / (2 * width);
  const double offset_x = -cx * span_x / width - left, offset_y = cy * span_y / height - top;
  pose.shift_x = offset_x * lens.horizontal_aperture / (2 * squeeze);
  pose.shift_y = offset_y * lens.horizontal_aperture / 2;
  // The lens: focal-normalised terms carry over; the tangential vector (p2, p1) turns with the view's roll.
  pose.lens_model = solve.lens.model;
  pose.k1 = solve.lens.k1; pose.k2 = solve.lens.k2; pose.k3 = solve.lens.k3;
  pose.p2 = c * solve.lens.p2 - s * solve.lens.p1;
  pose.p1 = s * solve.lens.p2 + c * solve.lens.p1;
  const auto* focal_spec = camera_number("camera.focal_length");
  if (!std::isfinite(pose.focal_length) || pose.focal_length < focal_spec->minimum || pose.focal_length > focal_spec->maximum ||
      std::abs(pose.shift_x) > 1e4 || std::abs(pose.shift_y) > 1e4)
    return fail("The solved lens does not fit the camera's film gate");
  return pose;
}

const GraphSolvedWrite* applied_solved_write(const GraphEvaluation& evaluation, const Uuid& owner, std::string_view property) noexcept {
  for (const auto& write : evaluation.solved_writes)
    if (write.applied && write.owner == owner && write.property == property) return &write;
  return nullptr;
}

std::string solved_channels_skipped_text(const Document& doc, const std::vector<Uuid>& owners, std::string_view property) {
  const auto family = property.starts_with("transform.position") ? "position"
      : property.starts_with("transform.rotation") ? "rotation"
      : property == "camera.focal_length" ? "focal length"
      : property.ends_with("_film_offset") ? "film offset" : "lens";
  const auto subject = owners.size() == 1 ? std::string(doc.name_of(owners.front())) : std::to_string(owners.size()) + " solved cameras:";
  return subject + " " + family + " is driven by the solve; skipped";
}

std::optional<NodeGraphTag> make_solved_camera_graph(const Document& doc, const Uuid& camera, const Uuid& tracker) {
  if (!camera_of(doc, camera) || !doc.motion_tracking.find(tracker)) return std::nullopt;
  NodeGraphTag tag;
  tag.id = make_uuid_v7();
  tag.name = "Solved Camera · " + std::string(doc.name_of(tracker));
  auto sample = make_node(K::solved_camera_sample, {0, 0});
  sample.reference = {true, tracker, {}};
  sample.name = std::string(doc.name_of(tracker));
  // Hold on: frames without a solved camera keep the nearest solved one (no jump to the authored pose).
  sample.boolean_values[0] = true;
  auto write = make_node(K::write_property, {520, 0});
  write.input_properties.assign(kSolvedCameraProperties.begin(), kSolvedCameraProperties.end());
  write.inputs.assign(write.input_properties.size(), std::nullopt);
  write.input_outputs.assign(write.input_properties.size(), {});
  for (std::size_t i = 0; i < kSolvedCameraProperties.size(); ++i) connect(write, i, sample, std::string(kSolvedCameraSockets[i]));
  std::vector<PropertyGraphNode> nodes{sample, write};
  tag.nodes = std::move(nodes);
  return tag;
}

bool solved_camera_drives_lens(const Document& doc, const Uuid& camera) {
  const auto* object = doc.object_of(camera);
  if (!object) return false;
  return std::ranges::any_of(object->node_graphs, [](const NodeGraphTag& graph) {
    if (!graph.enabled) return false;
    return std::ranges::any_of(graph.nodes, [&](const PropertyGraphNode& node) {
      if (node.kind != K::write_property) return false;
      for (std::size_t i = 0; i < node.input_properties.size(); ++i)
        if (node.input_properties[i] == kSolvedCameraProperties[9] && i < node.inputs.size() && node.inputs[i])
          if (const auto* from = graph_node(graph, *node.inputs[i]); from && from->kind == K::solved_camera_sample) return true;
      return false;
    });
  });
}

Uuid solved_camera_of(const Document& doc, const Uuid& tracker) {
  if (!doc.has_node_graphs()) return {};
  const auto reads = [&](const NodeGraphTag& graph) {
    return graph.enabled && std::ranges::any_of(graph.nodes, [&](const PropertyGraphNode& node) {
      return node.kind == K::solved_camera_sample && node.reference.absolute && node.reference.target == tracker;
    });
  };
  Uuid found;
  const auto visit = [&](const auto& self, const Uuid& id) -> bool {
    const auto* object = doc.object_of(id);
    if (!object) return false;
    if (std::ranges::any_of(object->node_graphs, reads) && camera_of(doc, id)) { found = id; return true; }
    return std::ranges::any_of(object->children, [&](const Uuid& child) { return self(self, child); });
  };
  for (const auto& board : doc.artboards())
    for (const auto& child : board.children)
      if (visit(visit, child)) return found;
  return {};
}
} // namespace vecto::core
