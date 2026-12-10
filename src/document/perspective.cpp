#include "vecto/core/perspective.hpp"
#include "vecto/core/document_algorithms.hpp"
#include "vecto/core/spatial.hpp"

namespace vecto::core {
std::optional<ProjectiveTransform> perspective_object_mapping(
    const Document& document, const Uuid& object) {
  const auto world = document.world_matrix(object);
  if (!world) return {};
  auto result = projective(*world);
  if (const auto plane = perspective_ancestor(document, object, PerspectiveRole::plane)) {
    if (const auto mapping = perspective_plane_mapping(document, *plane))
      result = compose(mapping->source_world_to_world, result);
    else {
      const auto* surface = document.find_group(*plane);
      const auto grid = perspective_ancestor(document, *plane, PerspectiveRole::grid);
      const auto* rig = grid ? document.find_group(*grid) : nullptr;
      if (surface && surface->enabled && (!rig || rig->enabled)) return {};
    }
  }
  if (spatial_inherited(document, object)) {
    const auto* board=document.owning_artboard(object);
    const auto camera=board?output_camera_view(document,*board):std::nullopt;
    const auto spatial=spatial_world(document,object);
    const auto inv=inverse(*world);
    if (!camera || !spatial || !inv) return {};
    const auto projection=compose(projective(affine_from(board->transform)),
        camera->project(compose(camera->world_to_view,compose(*spatial,spatial_matrix(*inv)))));
    result=compose(projection,result);
  }
  return result;
}
std::optional<Point> perspective_local_to_world(
    const Document& document, const Uuid& object, Point local) {
  const auto mapping = perspective_object_mapping(document, object);
  return mapping && mapping->in_front(local) ? mapping->map(local) : std::nullopt;
}
std::optional<Point> perspective_world_to_local(
    const Document& document, const Uuid& object, Point world) {
  const auto mapping = perspective_object_mapping(document, object);
  const auto inverse = mapping ? mapping->inverted() : std::nullopt;
  const auto local = inverse ? inverse->map(world) : std::nullopt;
  return local && mapping->in_front(*local) ? local : std::nullopt;
}
namespace {
using Column = std::array<double, 3>;
Column plus(Column a, Column b, double scale = 1.0) {
  for (unsigned i = 0; i < 3; ++i) a[i] += b[i] * scale;
  return a;
}
Column finite_axis(Point vanishing, Point origin, double scale) {
  const double weight = scale / std::max(1.0, std::hypot(vanishing.x - origin.x, vanishing.y - origin.y));
  return {vanishing.x * weight, vanishing.y * weight, weight};
}
}

std::optional<Uuid> perspective_ancestor(const Document& doc, const Uuid& node,
                                         PerspectiveRole role) {
  std::optional<Uuid> cursor{node};
  while (cursor) {
    if (const auto* group = doc.find_group(*cursor); group && group->perspective) {
      if (group->perspective->role == role) return cursor;
      // A nested rig is its own spatial system.
      if (group->perspective->role == PerspectiveRole::grid) return {};
    }
    cursor = doc.parent_of(*cursor);
  }
  return {};
}

std::optional<PerspectivePlaneMapping> perspective_plane_mapping(
    const Document& doc, const Uuid& plane, PerspectivePlaneStatus* status) {
  if (status) *status = PerspectivePlaneStatus::unavailable;
  const auto* surface = doc.find_group(plane);
  if (!surface || !surface->perspective || surface->perspective->role != PerspectiveRole::plane ||
      !surface->enabled) return {};
  const auto& placement = *surface->perspective;
  const auto grid_id = perspective_ancestor(doc, plane, PerspectiveRole::grid);
  const auto* grid = grid_id ? doc.find_group(*grid_id) : nullptr;
  if (!grid || !grid->enabled) return {};
  const auto& rig = *grid->perspective;
  const auto world = doc.world_matrix(grid->id);
  const auto source_world = doc.world_matrix(plane);
  if (!world || !source_world) return {};
  const auto world_inverse = inverse(*world);
  const auto source_inverse = inverse(*source_world);
  if (!world_inverse || !source_inverse) return {};

  const Point origin{rig.origin_x, rig.origin_y};
  const Column x = rig.mode == PerspectiveMode::one_point ? Column{rig.unit_scale, 0, 0}
      : finite_axis({rig.vanishing_x, rig.horizon}, origin, rig.unit_scale);
  const Column y = rig.mode == PerspectiveMode::three_point
      ? finite_axis({rig.vanishing_y_x, rig.vanishing_y_y}, origin, rig.unit_scale)
      : Column{0, -rig.unit_scale, 0};
  const Column z = finite_axis({rig.vanishing_z, rig.horizon}, origin, rig.unit_scale);
  double px = placement.position_x, py = placement.position_y, pz = placement.position_z;
  auto orientation = placement.orientation;
  std::optional<Rect> face_bounds;
  auto cursor = doc.parent_of(plane);
  bool bound_face = placement.face == PerspectiveFace::none;
  while (cursor && *cursor != grid->id) {
    const auto* parent = doc.find_group(*cursor);
    if (parent && parent->perspective && parent->perspective->role == PerspectiveRole::assembly) {
      const auto& assembly = *parent->perspective;
      px += assembly.position_x; py += assembly.position_y; pz += assembly.position_z;
      if (!bound_face) {
        switch (placement.face) {
          case PerspectiveFace::front:
            orientation = PerspectiveOrientation::xy; pz += assembly.depth;
            face_bounds = Rect{0, -assembly.height, assembly.width, assembly.height}; break;
          case PerspectiveFace::left:
          case PerspectiveFace::right:
            orientation = PerspectiveOrientation::zy;
            if (placement.face == PerspectiveFace::right) px += assembly.width;
            face_bounds = Rect{0, -assembly.height, assembly.depth, assembly.height}; break;
          case PerspectiveFace::bottom:
          case PerspectiveFace::top:
            orientation = PerspectiveOrientation::xz;
            if (placement.face == PerspectiveFace::top) py += assembly.height;
            face_bounds = Rect{0, 0, assembly.width, assembly.depth}; break;
          case PerspectiveFace::none: break;
        }
        bound_face = true;
      }
    }
    cursor = doc.parent_of(*cursor);
  }
  if (!bound_face) return {};
  Column o = plus(plus(plus({origin.x, origin.y, 1}, x, px), y, py), z, pz);
  Column u = orientation == PerspectiveOrientation::zy ? z : x;
  Column v = orientation == PerspectiveOrientation::xz ? z : plus({0, 0, 0}, y, -1);
  const double handedness = u[0] * (v[1] * o[2] - o[1] * v[2])
      - v[0] * (u[1] * o[2] - o[1] * u[2]) + o[0] * (u[1] * v[2] - v[1] * u[2]);
  const bool front_u_reversed = orientation == PerspectiveOrientation::xy
      ? rig.mode != PerspectiveMode::one_point
      : orientation == PerspectiveOrientation::xz && rig.mode == PerspectiveMode::one_point;
  if (!std::isfinite(handedness)) return {};
  if ((front_u_reversed ? -handedness : handedness) <= 0) {
    if (status) *status = PerspectivePlaneStatus::hidden;
    return {};
  }
  const bool reverse_u = front_u_reversed != placement.facing;
  // A receding spatial axis can point left on screen. Front-facing artwork
  // still needs a non-mirrored source frame, in every projection mode.
  if (reverse_u) {
    if (face_bounds) {
      const double opposite_edge = 2 * face_bounds->x + face_bounds->width;
      o = plus(o, u, opposite_edge);
      if (orientation == PerspectiveOrientation::zy) pz += opposite_edge;
      else px += opposite_edge;
    }
    for (auto& coefficient : u) coefficient = -coefficient;
  }
  const ProjectiveTransform h{{u[0], v[0], o[0], u[1], v[1], o[1], u[2], v[2], o[2]}};
  if (!h.inverted()) {
    if (status) *status = PerspectivePlaneStatus::hidden;
    return {};
  }
  // Ordinary hierarchy transforms above/below a plane remain source-space
  // affine transforms. The shared rig transform is applied after projection.
  const auto deformation = compose(compose(projective(*world), h), projective(*world_inverse));
  const auto plane_to_world = compose(deformation, projective(*source_world));
  const auto inverse_plane = plane_to_world.inverted();
  const auto inverse_deformation = deformation.inverted();
  if (!inverse_plane || !inverse_deformation) return {};
  PerspectivePlaneMapping result{grid->id, plane, plane_to_world, *inverse_plane,
      deformation, *inverse_deformation, face_bounds, front_u_reversed};
  const auto relative = compose(*world_inverse, *source_world);
  Column spatial_u = orientation == PerspectiveOrientation::zy ? Column{0,0,1} : Column{1,0,0};
  const Column spatial_v = orientation == PerspectiveOrientation::xz ? Column{0,0,1} : Column{0,-1,0};
  if (reverse_u) for (auto& value : spatial_u) value = -value;
  result.spatial_origin = plus(plus({px,py,pz}, spatial_u, relative.tx), spatial_v, relative.ty);
  result.spatial_u = plus(plus({}, spatial_u, relative.a), spatial_v, relative.b);
  result.spatial_v = plus(plus({}, spatial_u, relative.c), spatial_v, relative.d);
  if (status) *status = PerspectivePlaneStatus::visible;
  return result;
}

Uuid perspective_property_owner(const Document& doc, const Uuid& node, std::string_view property) {
  const auto* group = doc.find_group(node);
  if (property.starts_with("perspective.") && group && group->perspective &&
      group->perspective->face != PerspectiveFace::none) {
    if (const auto owner = perspective_ancestor(doc, node, PerspectiveRole::assembly)) return *owner;
  }
  return node;
}

std::optional<Rect> perspective_face_bounds(const Document& doc, const Uuid& plane) {
  const auto* group = doc.find_group(plane);
  const auto owner = perspective_ancestor(doc, plane, PerspectiveRole::assembly);
  const auto* assembly = owner ? doc.find_group(*owner) : nullptr;
  if (!group || !group->perspective || !assembly) return {};
  const auto& dimensions = *assembly->perspective;
  switch (group->perspective->face) {
    case PerspectiveFace::front: return Rect{0, -dimensions.height, dimensions.width, dimensions.height};
    case PerspectiveFace::left: case PerspectiveFace::right:
      return Rect{0, -dimensions.height, dimensions.depth, dimensions.height};
    case PerspectiveFace::top: case PerspectiveFace::bottom:
      return Rect{0, 0, dimensions.width, dimensions.depth};
    case PerspectiveFace::none: return {};
  }
  return {};
}

std::optional<ProjectiveTransform> perspective_spatial_axis(
    const Document& doc, const Uuid& node, unsigned axis, std::array<double, 3> offset) {
  const auto grid_id = perspective_ancestor(doc, node, PerspectiveRole::grid);
  const auto* grid = grid_id ? doc.find_group(*grid_id) : nullptr;
  const auto world = grid ? doc.world_matrix(grid->id) : std::nullopt;
  if (!grid || !grid->enabled || !world || axis > 2) return {};
  const auto& rig = *grid->perspective;
  const Point origin{rig.origin_x, rig.origin_y};
  const std::array<Column, 3> axes{{
      rig.mode == PerspectiveMode::one_point ? Column{rig.unit_scale, 0, 0}
          : finite_axis({rig.vanishing_x, rig.horizon}, origin, rig.unit_scale),
      rig.mode == PerspectiveMode::three_point
          ? finite_axis({rig.vanishing_y_x, rig.vanishing_y_y}, origin, rig.unit_scale)
          : Column{0, -rig.unit_scale, 0},
      finite_axis({rig.vanishing_z, rig.horizon}, origin, rig.unit_scale)}};
  for (std::optional<Uuid> cursor{node}; cursor && cursor != grid_id; cursor = doc.parent_of(*cursor)) {
    const auto* group = doc.find_group(*cursor);
    if (!group || !group->perspective) continue;
    offset[0] += group->perspective->position_x;
    offset[1] += group->perspective->position_y;
    offset[2] += group->perspective->position_z;
  }
  Column location{origin.x, origin.y, 1};
  for (unsigned i = 0; i < 3; ++i) location = plus(location, axes[i], offset[i]);
  const auto to_world = [&](Column value) -> Column {
    return {world->a * value[0] + world->c * value[1] + world->tx * value[2],
            world->b * value[0] + world->d * value[1] + world->ty * value[2], value[2]};
  };
  const auto o = to_world(location), d = to_world(axes[axis]);
  const double dx = d[0] * o[2] - o[0] * d[2], dy = d[1] * o[2] - o[1] * d[2];
  const double length = std::hypot(dx, dy);
  if (length < 1e-9 || o[2] <= 1e-8) return {};
  ProjectiveTransform mapping{{d[0], -dy / length, o[0], d[1], dx / length, o[1], d[2], 0, o[2]}};
  return mapping.inverted() ? std::optional{mapping} : std::nullopt;
}

} // namespace vecto::core
