// File > Export 3D Layer (docs/features/alembic.md section 14): one frame of a 3D Layer as the
// writer-neutral export model. Meshes, lights, cards and catchers come from the path tracer's
// gather (gather_layer_3d) and mesh builders, so the file holds what the layer renders; particles
// and Trails from the particle baker's read-back; point clouds from the capture records.
#include "layer_3d_export_frame.hpp"

#include "../../renderer/particles_3d_bake.hpp"
#include "solid/geometry/parametric_mesh.hpp"
#include "solid/geometry/solid_geometry.hpp"
#include "solid/render/gltf_mesh_transport.hpp"
#include "solid/render/solid_frame_gather.hpp"
#include "vecto/core/camera_scene.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/gaussian_splat_source.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/layer_3d_scene.hpp"
#include "vecto/core/motion_tracking.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include "vecto/core/spatial.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <map>
#include <unordered_map>
#include <unordered_set>
#include <optional>
#include <stdexcept>

namespace vecto::ui::windows {
namespace {
using core::Layer3DExportAttribute;
using core::Layer3DExportNode;
using core::Layer3DExportNodeKind;
using core::SpatialMatrix;

std::array<float, 3> to_float(const core::SpatialPoint& p) { return {float(p.x), float(p.y), float(p.z)}; }

float srgb_to_linear(float value) {
  if (value <= 0.04045F) return value / 12.92F;
  return std::pow((value + 0.055F) / 1.055F, 2.4F);
}

Layer3DExportAttribute attribute(std::string name, unsigned components, std::size_t count) {
  Layer3DExportAttribute result;
  result.name = std::move(name);
  result.components = components;
  result.values.reserve(count * components);
  return result;
}

// The Material a mesh shades with: its Material tag's, else its glTF primitive's.
std::string material_name(const core::Document& document, const solid::SolidFrameObject& object) {
  if (object.surface_material)
    if (const auto* material = document.surface_materials.find(object.surface_material->material))
      return material->name;
  if (!object.gltf || !object.gltf->source) return {};
  const auto& source = *object.gltf->source;
  if (object.gltf_node >= source.nodes.size()) return {};
  const auto& node = source.nodes[object.gltf_node];
  if (!node.mesh || *node.mesh >= source.meshes.size()) return {};
  const auto& primitives = source.meshes[*node.mesh].primitives;
  if (object.gltf_primitive >= primitives.size()) return {};
  const auto& material = primitives[object.gltf_primitive].material;
  if (!material || *material >= source.materials.size()) return {};
  return source.materials[*material].name;
}

// The renderer's mesh in the export model: corners face-varying, as Alembic stores them.
core::Layer3DExportMesh export_mesh(const solid::Mesh& mesh, const core::Layer3DExportSettings& settings) {
  core::Layer3DExportMesh result;
  result.positions.reserve(mesh.vertices.size());
  for (const auto& v : mesh.vertices) result.positions.push_back({v.x, v.y, v.z});
  result.triangles.reserve(mesh.triangles.size() * 3);
  for (const auto& t : mesh.triangles) result.triangles.insert(result.triangles.end(), {t.a, t.b, t.c});
  const auto corners = result.triangles.size();
  if (settings.normals) {
    result.normals.reserve(corners);
    const bool indexed = mesh.normal_triangles.size() == mesh.triangles.size();
    for (std::size_t face = 0; face < mesh.triangles.size(); ++face) {
      const auto& t = mesh.triangles[face];
      if (!mesh.normals.empty()) {
        const auto& n = indexed ? mesh.normal_triangles[face] : t;
        for (const auto index : {n.a, n.b, n.c}) {
          const auto& normal = index < mesh.normals.size() ? mesh.normals[index] : solid::Vec3{0, 0, 1};
          result.normals.push_back({normal.x, normal.y, normal.z});
        }
        continue;
      }
      // Flat shading: the geometric face normal.
      const auto& a = mesh.vertices[t.a];
      const auto& b = mesh.vertices[t.b];
      const auto& c = mesh.vertices[t.c];
      const float ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z;
      const float vx = c.x - a.x, vy = c.y - a.y, vz = c.z - a.z;
      std::array<float, 3> n{uy * vz - uz * vy, uz * vx - ux * vz, ux * vy - uy * vx};
      const float length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
      if (length > 0)
        for (auto& component : n) component /= length;
      for (int k = 0; k < 3; ++k) result.normals.push_back(n);
    }
  }
  const bool surface = mesh.surface.size() == mesh.vertices.size();
  if (settings.uvs && surface) {
    result.uvs.reserve(corners);
    for (const auto index : result.triangles) result.uvs.push_back({mesh.surface[index].uv[0][0], mesh.surface[index].uv[0][1]});
  }
  if (settings.vertex_colors && surface) {
    const bool coloured = std::ranges::any_of(mesh.surface, [](const solid::SurfaceVertex& vertex) {
      return vertex.color[0] != 1 || vertex.color[1] != 1 || vertex.color[2] != 1 || vertex.color[3] != 1;
    });
    if (coloured) {
      result.colors.reserve(corners);
      for (const auto index : result.triangles) {
        const auto& c = mesh.surface[index].color;
        result.colors.push_back({c[0], c[1], c[2], c[3]});
      }
    }
  }
  return result;
}

SpatialMatrix relative(const SpatialMatrix& parent_world, const SpatialMatrix& world) {
  const auto inverse = core::inverse(parent_world);
  return inverse ? core::compose(*inverse, world) : world;
}

// What one object of the layer exports: a node's shape and placement before the hierarchy.
struct Shape final {
  core::Uuid owner;
  std::string suffix;  // Extra fragments of one object: "#1", "#2"...
  std::string name;
  SpatialMatrix world;  // Artboard space from node space.
  Layer3DExportNode node;
};
}  // namespace

struct Layer3DExportCollector::Impl final {
  core::Uuid layer;
  core::Layer3DExportSettings settings;
  std::unordered_set<core::Uuid> hidden;
  std::optional<renderer::Particle3DBaker> baker;
  bool baker_failed{};
  std::vector<std::string> warnings;

  void warn(std::string text) {
    if (std::ranges::find(warnings, text) == warnings.end()) warnings.push_back(std::move(text));
  }
  [[nodiscard]] bool is_hidden(const core::Document& document, core::Uuid id) const {
    for (std::optional<core::Uuid> at = id; at && !at->empty(); at = document.parent_of(*at)) {
      if (hidden.contains(*at)) return true;
      if (*at == layer) break;
    }
    return false;
  }

  // Alembic cameras are perspective only. An orthographic view becomes the perspective camera
  // with the same focal length and film back, moved back along its view until the plane
  // through its original position fills the same gate. Orthographic intrinsics give pixels
  // per world unit; the perspective ones give pixels per unit of X/Z.
  static void make_perspective(Layer3DExportNode& node) {
    auto& camera = *node.camera;
    auto& in = camera.intrinsics;
    const double film = camera.lens.horizontal_aperture;  // cm
    if (in.fx <= 0 || in.fy <= 0 || film <= 0 || camera.width <= 0) return;
    const double visible = camera.width / in.fx;  // World units across the gate.
    const double distance = camera.lens.focal_length / 10 * visible / film;
    in.fx *= distance;
    in.fy *= distance;
    in.orthographic = false;
    SpatialMatrix back;
    back.m[11] = -distance;
    node.local = core::compose(node.local, back);
    const double centimeters = distance * 2.54 / 96;
    camera.lens.near_clip += centimeters;
    camera.lens.far_clip += centimeters;
    camera.lens.focus_distance += centimeters;
  }

  void add_camera(const core::Layer3DScope& scope, std::vector<Layer3DExportNode>& nodes) {
    if (!settings.camera || !scope.camera) return;
    const auto& view = *scope.camera;
    Layer3DExportNode node;
    node.key = "camera";
    node.name = "Camera";
    node.kind = Layer3DExportNodeKind::camera;
    node.local = core::inverse(view.world_to_view).value_or(SpatialMatrix{});
    node.camera = core::Layer3DExportCamera{view.lens, core::camera_intrinsics(view), view.width, view.height};
    const auto& lens = view.lens;
    if (lens.projection != core::CameraProjection::perspective) {
      make_perspective(node);
      warn("The camera is orthographic; it was written as a perspective camera moved back along its view, "
           "framing the plane through its position the same");
    }
    if (lens.distortion_k1 != 0 || lens.distortion_k2 != 0 || lens.distortion_k3 != 0 || lens.distortion_p1 != 0 ||
        lens.distortion_p2 != 0)
      warn("The camera's lens distortion is not part of the Alembic camera; other software shows the image undistorted");
    nodes.push_back(std::move(node));
  }

  void add_particles(const std::shared_ptr<const core::Particle3DFrame>& frame, const core::Document& sampled,
                     std::vector<Layer3DExportNode>& nodes) {
    if (!settings.particles || baker_failed) return;
    if (!baker) {
      try {
        baker.emplace();
      } catch (const std::exception& error) {
        baker_failed = true;
        warn(std::string("Particles were left out: ") + error.what());
        return;
      }
    }
    const auto record = baker->export_frame(frame);
    const auto key = frame->owner.text();
    const std::string name(sampled.name_of(frame->owner));
    const bool visible = !is_hidden(sampled, frame->owner);
    const auto count = record.particles.size();
    Layer3DExportNode node;
    node.key = key;
    node.name = name;
    node.kind = Layer3DExportNodeKind::points;
    node.visible = visible;
    core::Layer3DExportPoints points;
    points.positions.reserve(count);
    points.ids.reserve(count);
    auto color = attribute("Cd", 3, count), opacity = attribute("Alpha", 1, count), age = attribute("age", 1, count),
         life = attribute("life", 1, count), normalized = attribute("nage", 1, count),
         orient = attribute("orient", 4, count), copy = attribute("copy_index", 1, count);
    color.color = true;
    for (const auto& particle : record.particles) {
      points.positions.push_back(particle.position);
      points.ids.push_back(particle.id);
      if (settings.velocity) points.velocities.push_back(particle.velocity);
      if (settings.size) points.widths.push_back(particle.size);
      color.values.insert(color.values.end(), particle.color.begin(), particle.color.end());
      opacity.values.push_back(particle.opacity);
      age.values.push_back(particle.age);
      life.values.push_back(particle.life);
      normalized.values.push_back(particle.life > 0 ? std::clamp(particle.age / particle.life, 0.F, 1.F) : 0.F);
      orient.values.insert(orient.values.end(), particle.orientation.begin(), particle.orientation.end());
      copy.values.push_back(float(particle.copy));
    }
    if (settings.color) points.attributes.push_back(std::move(color));
    if (settings.opacity) points.attributes.push_back(std::move(opacity));
    if (settings.age) points.attributes.push_back(std::move(age));
    if (settings.life) points.attributes.push_back(std::move(life));
    if (settings.normalized_age) points.attributes.push_back(std::move(normalized));
    if (settings.orientation) points.attributes.push_back(std::move(orient));
    if (settings.copy_index) points.attributes.push_back(std::move(copy));
    node.points = std::move(points);
    nodes.push_back(std::move(node));
    if (settings.trails) add_trails(*frame, record, sampled, key, visible, nodes);
  }

  // One linear curve per particle and Trail object, newest point first.
  void add_trails(const core::Particle3DFrame& frame, const renderer::Particle3DExportRecord& record,
                  const core::Document& sampled, const std::string& system, bool visible,
                  std::vector<Layer3DExportNode>& nodes) {
    for (std::uint32_t index = 0; index < frame.trails.size(); ++index) {
      const auto& trail = frame.trails[index];
      core::Layer3DExportCurves curves;
      auto color = attribute("Cd", 3, 0), opacity = attribute("Alpha", 1, 0);
      color.color = true;
      for (const auto& history : record.trails) {
        if (history.trail != index) continue;
        const auto particle = std::ranges::lower_bound(record.particles, history.id, {},
                                                       &renderer::Particle3DExportParticle::id);
        const bool found = particle != record.particles.end() && particle->id == history.id;
        curves.counts.push_back(std::int32_t(history.points.size()));
        for (const auto& point : history.points) {
          curves.positions.push_back({point[0], point[1], point[2]});
          // Shaping along the trail: 0 at the particle, 1 at Length seconds behind it.
          const double along = trail.length > 0 ? std::clamp((frame.seconds - point[3]) / trail.length, 0.0, 1.0) : 0.0;
          const auto& sample = trail.along[std::size_t(std::lround(along * double(core::kParticleTrailSamples - 1)))];
          curves.widths.push_back(float(trail.width * sample.width));
          std::array<float, 3> rgb{sample.color[0], sample.color[1], sample.color[2]};
          if (trail.color == core::Particle3DTrailColor::particle)
            rgb = found ? particle->color : std::array<float, 3>{1, 1, 1};
          for (auto& channel : rgb) channel *= float(trail.intensity > 0 ? trail.intensity : 1);
          color.values.insert(color.values.end(), rgb.begin(), rgb.end());
          opacity.values.push_back(float(trail.opacity * sample.opacity) * (found ? particle->opacity : 1.F));
        }
      }
      if (settings.color) curves.attributes.push_back(std::move(color));
      if (settings.opacity) curves.attributes.push_back(std::move(opacity));
      Layer3DExportNode node;
      node.key = system + "/trail/" + trail.id.text();
      node.parent = system;
      node.name = std::string(sampled.name_of(trail.id));
      if (node.name.empty()) node.name = "Trail";
      node.kind = Layer3DExportNodeKind::curves;
      node.visible = visible;
      node.curves = std::move(curves);
      nodes.push_back(std::move(node));
    }
  }

  // A Gaussian Splat capture: Dense Point Clouds (Vecto's point-cloud-*.ply files) export
  // as points with colours and normals; other captures as a null to replace.
  void add_splat(const core::Particle3DFrame& frame, const core::Document& sampled, std::vector<Shape>& shapes) {
    const auto* image = sampled.raster.find_image(frame.owner);
    const auto file = image ? std::filesystem::path(image->locator).filename().string() : std::string{};
    const bool dense = file.starts_with("point-cloud-");
    if (dense ? !settings.point_clouds : !settings.splats) return;
    Shape shape;
    shape.owner = frame.owner;
    shape.name = std::string(sampled.name_of(frame.owner));
    shape.world = frame.output_from_local;
    if (!dense || !frame.splats || !frame.splats->source) {
      shape.node.role = "gaussian_splat";
      shapes.push_back(std::move(shape));
      return;
    }
    const auto& source = *frame.splats->source;
    const bool srgb = core::splat_capture_srgb(frame.splats->settings, source);
    core::Layer3DExportPoints points;
    points.positions.reserve(source.count);
    auto color = attribute("Cd", 3, settings.point_colors ? source.count : 0);
    color.color = true;
    auto normal = attribute("N", 3, settings.point_normals ? source.count : 0);
    normal.vector = true;
    const bool normals = settings.point_normals && source.normals.size() == source.count;
    for (std::size_t index = 0; index < source.count; ++index) {
      const auto splat = core::splat_at(source, index);
      points.positions.push_back(splat.centre);
      points.ids.push_back(index);
      if (settings.point_colors)
        for (const float coefficient : splat.sh0) {
          const float value = std::max(0.F, 0.5F + 0.28209479F * coefficient);
          color.values.push_back(srgb ? srgb_to_linear(value) : value);
        }
      if (normals) {
        const auto n = core::splat_normal_at(source, index);
        normal.values.insert(normal.values.end(), n.begin(), n.end());
      }
    }
    if (settings.point_colors) points.attributes.push_back(std::move(color));
    if (normals) points.attributes.push_back(std::move(normal));
    shape.node.kind = Layer3DExportNodeKind::points;
    shape.node.points = std::move(points);
    shapes.push_back(std::move(shape));
  }

  // The solved 3D positions of motion trackers on the layer's artboard.
  void add_landmarks(const core::Document& sampled, const core::Uuid& artboard, std::vector<Layer3DExportNode>& nodes) {
    if (!settings.point_clouds || !settings.landmarks) return;
    for (const auto& tracker : sampled.motion_tracking.all()) {
      if (!tracker.solve) continue;
      const auto* board = sampled.owning_artboard(tracker.owner);
      if (!board || board->id != artboard) continue;
      const auto scene = core::camera_scene_frame(*tracker.solve, tracker.scene);
      core::Layer3DExportPoints points;
      for (std::size_t index = 0; index < tracker.solve->tracks.size(); ++index) {
        const auto& track = tracker.solve->tracks[index];
        if (track.state != core::SolvedTrackState::landmark) continue;
        const auto point = core::scene_landmark(*tracker.solve, scene, track.track, 0);
        if (!point) continue;
        points.positions.push_back({float((*point)[0]), float((*point)[1]), float((*point)[2])});
        points.ids.push_back(index);
      }
      if (points.positions.empty()) continue;
      Layer3DExportNode node;
      node.key = tracker.owner.text() + "/landmarks";
      node.name = std::string(sampled.name_of(tracker.owner)) + " Landmarks";
      node.kind = Layer3DExportNodeKind::points;
      node.points = std::move(points);
      nodes.push_back(std::move(node));
    }
  }

  void add_meshes(const solid::SolidGather& gather, const core::Document& sampled, std::vector<Shape>& shapes) {
    if (!settings.meshes) return;
    std::unordered_map<core::Uuid, int> fragments;
    for (const auto& object : gather.objects) {
      solid::Mesh mesh;
      try {
        mesh = object.gltf ? solid::make_gltf_mesh(object)
             : object.parametric_3d ? solid::make_parametric_mesh(*object.parametric_3d)
             : object.path ? solid::make_solid_mesh(*object.path, object.solid)
                           : solid::Mesh{};
      } catch (const std::exception&) {
        continue;  // No closed filled area: nothing renders either.
      }
      if (mesh.triangles.empty()) continue;
      Shape shape;
      shape.owner = object.owner;
      const auto fragment = fragments[object.owner]++;
      if (fragment > 0) shape.suffix = "#" + std::to_string(fragment);
      shape.name = std::string(sampled.name_of(object.owner));
      shape.world = object.placement;
      shape.node.kind = Layer3DExportNodeKind::mesh;
      shape.node.mesh = export_mesh(mesh, settings);
      if (settings.material_names) shape.node.mesh->material = material_name(sampled, object);
      shapes.push_back(std::move(shape));
    }
  }

  void add_nulls(const solid::SolidGather& gather, const core::Document& sampled, std::vector<Shape>& shapes) {
    const auto add = [&](const core::Uuid& owner, const SpatialMatrix& placement, const char* role) {
      Shape shape;
      shape.owner = owner;
      shape.name = std::string(sampled.name_of(owner));
      shape.world = placement;
      shape.node.role = role;
      shapes.push_back(std::move(shape));
    };
    if (settings.lights)
      for (const auto& light : gather.lights) add(light.owner, light.placement, "light");
    if (settings.cards)
      for (const auto& card : gather.cards) add(card.owner, card.placement, "card");
    if (settings.catchers)
      for (const auto& catcher : gather.catchers) add(catcher.owner, catcher.placement, "shadow_catcher");
  }

  // Places the shapes in the layer's hierarchy: each object under its nearest exported (or
  // grouping) ancestor inside the layer, relative to that node's exported placement.
  void place(std::vector<Shape>& shapes, const core::Document& sampled, const core::Uuid& artboard,
             std::vector<Layer3DExportNode>& nodes) {
    std::map<std::string, SpatialMatrix> worlds;  // Exported nodes by key.
    std::unordered_map<core::Uuid, Shape*> primary;  // Each object's first shape.
    for (auto& shape : shapes)
      if (shape.suffix.empty()) primary.emplace(shape.owner, &shape);
    const auto finish = [&](Shape& shape, const std::string& parent) {
      auto node = std::move(shape.node);
      node.key = shape.owner.text() + shape.suffix;
      node.parent = parent;
      node.name = shape.name.empty() ? std::string("object") : shape.name;
      node.visible = !is_hidden(sampled, shape.owner);
      node.local = relative(parent.empty() ? SpatialMatrix{} : worlds.at(parent), shape.world);
      worlds[node.key] = shape.world;
      nodes.push_back(std::move(node));
    };
    // Ensures `id`'s node (a group null when it has no shape of its own); returns its key.
    std::function<std::string(const core::Uuid&)> ensure = [&](const core::Uuid& id) -> std::string {
      if (id.empty() || id == layer || id == artboard) return {};
      const auto key = id.text();
      if (worlds.contains(key)) return key;
      const auto parent_id = sampled.parent_of(id);
      const auto parent = parent_id ? ensure(*parent_id) : std::string{};
      if (const auto found = primary.find(id); found != primary.end()) {
        finish(*found->second, parent);
        return key;
      }
      Layer3DExportNode group;
      group.key = key;
      group.parent = parent;
      group.name = std::string(sampled.name_of(id));
      group.role = "group";
      group.visible = !is_hidden(sampled, id);
      const auto world = core::spatial_world(sampled, id).value_or(parent.empty() ? SpatialMatrix{} : worlds.at(parent));
      group.local = relative(parent.empty() ? SpatialMatrix{} : worlds.at(parent), world);
      worlds[key] = world;
      nodes.push_back(std::move(group));
      return key;
    };
    for (auto& shape : shapes) {
      if (settings.flatten) {
        finish(shape, {});
        continue;
      }
      if (shape.suffix.empty()) {
        (void)ensure(shape.owner);
        continue;
      }
      finish(shape, ensure(shape.owner));  // Extra fragments under the object's first.
    }
  }
};

Layer3DExportCollector::Layer3DExportCollector(core::Uuid layer, core::Layer3DExportSettings settings,
                                               std::unordered_set<core::Uuid> hidden)
    : impl_(std::make_unique<Impl>()) {
  impl_->layer = layer;
  impl_->settings = settings;
  impl_->hidden = std::move(hidden);
}
Layer3DExportCollector::~Layer3DExportCollector() = default;

const std::vector<std::string>& Layer3DExportCollector::warnings() const noexcept { return impl_->warnings; }

core::Layer3DExportFrame Layer3DExportCollector::collect(const core::EvaluatedScene& scene, const core::Document& sampled,
                                                         std::int64_t frame, double seconds) {
  auto& self = *impl_;
  const core::Layer3DScope* scope{};
  if (scene.layers_3d)
    for (const auto& layer : scene.layers_3d->layers)
      if (layer.key.owner == self.layer) {
        scope = &layer;
        break;
      }
  if (!scope)
    throw std::runtime_error("The 3D Layer is not drawn on frame " + std::to_string(frame) +
                             ". Make it visible and enabled, then export again.");
  core::Layer3DExportFrame result;
  result.frame = frame;
  result.seconds = seconds;
  self.add_camera(*scope, result.nodes);
  const auto gather = solid::gather_layer_3d(scene, sampled, *scope);
  std::vector<Shape> shapes;
  self.add_meshes(gather, sampled, shapes);
  self.add_nulls(gather, sampled, shapes);
  for (const auto& command : scope->body_program)
    if (command.particles && command.particles->splats) self.add_splat(*command.particles, sampled, shapes);
  self.place(shapes, sampled, scope->key.artboard, result.nodes);
  for (const auto& command : scope->body_program)
    if (command.particles && !command.particles->splats) self.add_particles(command.particles, sampled, result.nodes);
  self.add_landmarks(sampled, scope->key.artboard, result.nodes);
  return result;
}
}  // namespace vecto::ui::windows
