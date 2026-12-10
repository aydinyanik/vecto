#pragma once

// Material graph programs in the path tracer (docs/features/shader-graph.md 7.2): built-in
// inputs of a hit in document space (5.2), the `surface` and `opacity` segments, and their
// outputs applied to the material the OpenPBR BSDF consumes. CUDA and Embree share this code.
// The `displacement` segment runs at micro-vertices instead (micro_displacement.hpp).

#include "vecto/core/shader_interpreter.hpp"
#include "shader_bevel_probe.hpp"

namespace vecto::solid {

// Solid world is document space mapped by (x, -y, -z) / 100 (scene.hpp, kWorldUnitsPerPixel);
// shader inputs use document space: pixels, Y down, Z away from the viewer.
SOLID_DEVICE inline core::shader::ShaderValue program_point(glm::vec3 world) {
  return core::shader::ShaderValue{world.x * 100.f, -world.y * 100.f, -world.z * 100.f, 0.f};
}
// Object space (5.2) is document pixels of the mesh's own frame: its local position times the
// material's per-mesh axes (Material::program_object; 1 for primitives, the glTF source scale
// with Y and Z flipped for glTF metres).
SOLID_DEVICE inline core::shader::ShaderValue program_object_point(const Material& m, glm::vec3 local) {
  return core::shader::ShaderValue{local.x * m.program_object[0], local.y * m.program_object[1],
                                   local.z * m.program_object[2], 0.f};
}
// Document pixels per mesh-local unit, the axes' mean length (texture footprints).
SOLID_DEVICE inline float program_object_scale(const Material& m) {
  const auto volume = glm::abs(m.program_object[0] * m.program_object[1] * m.program_object[2]);
  return glm::pow(glm::max(volume, 1e-30f), 1.f / 3.f);
}
SOLID_DEVICE inline core::shader::ShaderValue program_direction(glm::vec3 world) {
  return core::shader::ShaderValue{world.x, -world.y, -world.z, 0.f};
}
SOLID_DEVICE inline glm::vec3 program_world_direction(const core::shader::ShaderValue& value) {
  return glm::vec3(value.x, -value.y, -value.z);
}

SOLID_DEVICE inline core::shader::ShaderProgramView program_view(const TransportScene& scene, const Material& m) {
  core::shader::ShaderProgramView view;
  view.words = scene.shader_words + m.program;
  view.word_count = m.program_words;
  view.pool = scene.shader_pool + m.pool * 4u;
  view.pool_rows = m.pool_rows;
  return view;
}

// The linear part of an instance's world-from-local transform, by its columns.
struct ProgramFrame {
  glm::vec3 x, y, z;
};
SOLID_DEVICE inline ProgramFrame program_frame(const Instance& instance) {
  const auto& m = instance.world_from_local.values;
  return {glm::vec3(m[0], m[4], m[8]), glm::vec3(m[1], m[5], m[9]), glm::vec3(m[2], m[6], m[10])};
}
SOLID_DEVICE inline glm::vec3 program_world_vector(const ProgramFrame& frame, glm::vec3 local) {
  return local.x * frame.x + local.y * frame.y + local.z * frame.z;
}

// A shading point: the object-space position and smooth normal of the surface rays meet (a
// diced mesh's displaced micro-mesh), and where it lies on the surface that texture
// coordinates and tangents come from (diced_mesh.hpp).
struct ProgramPoint {
  glm::vec3 local{0.f};
  glm::vec3 normal_local{0.f, 0.f, 1.f}; // smooth, not normalized
  SurfaceHit surface;
};

SOLID_DEVICE inline ProgramPoint program_hit_point(const TransportScene& scene, Hit hit) {
  const auto& instance = scene.instances[hit.instance];
  const auto& mesh = scene.meshes[instance.mesh];
  const auto triangle = mesh.triangles[hit.triangle];
  const auto weight = glm::vec3(1.f - hit.u - hit.v, hit.u, hit.v);
  ProgramPoint point;
  point.local = weight.x * v(mesh.vertices[triangle.a]) + weight.y * v(mesh.vertices[triangle.b]) +
                weight.z * v(mesh.vertices[triangle.c]);
  point.normal_local = glm::cross(v(mesh.vertices[triangle.b]) - v(mesh.vertices[triangle.a]),
                                  v(mesh.vertices[triangle.c]) - v(mesh.vertices[triangle.a]));
  if (mesh.normals) {
    const auto normals = mesh.normal_triangles ? mesh.normal_triangles[hit.triangle] : triangle;
    point.normal_local = weight.x * v(mesh.normals[normals.a]) + weight.y * v(mesh.normals[normals.b]) +
                         weight.z * v(mesh.normals[normals.c]);
  }
  point.surface = surface_hit(mesh, hit);
  return point;
}

// The World tangent (document space) with the bitangent sign in w, for Normal Map (5.5): the
// mesh's tangents, or one derived from the UVs as fixed normal maps derive it. A diced mesh
// uses its base surface's.
SOLID_DEVICE inline core::shader::ShaderValue program_tangent(const Instance& instance, SurfaceHit at,
                                                              glm::vec3 normal, const Material& m) {
  const auto& mesh = *at.mesh;
  const auto hit = at.hit;
  const core::shader::ShaderValue none{1.f, 0.f, 0.f, 1.f};
  if (!mesh.surface) return none;
  const auto tri = mesh.triangles[hit.triangle];
  const auto& a = mesh.surface[tri.a];
  const auto& b = mesh.surface[tri.b];
  const auto& c = mesh.surface[tri.c];
  glm::vec3 tangent;
  float sign = 1;
  if (a.tangent[3] != 0) {
    tangent = (1 - hit.u - hit.v) * glm::vec3(a.tangent[0], a.tangent[1], a.tangent[2]) +
              hit.u * glm::vec3(b.tangent[0], b.tangent[1], b.tangent[2]) +
              hit.v * glm::vec3(c.tangent[0], c.tangent[1], c.tangent[2]);
    sign = a.tangent[3];
  } else {
    const unsigned set = m.program_uv_set == ~0u ? 0u : m.program_uv_set;
    const glm::vec2 du(b.uv[set][0] - a.uv[set][0], b.uv[set][1] - a.uv[set][1]);
    const glm::vec2 dv(c.uv[set][0] - a.uv[set][0], c.uv[set][1] - a.uv[set][1]);
    const auto determinant = du.x * dv.y - du.y * dv.x;
    if (glm::abs(determinant) < 1e-12f) return none;
    tangent = ((v(mesh.vertices[tri.b]) - v(mesh.vertices[tri.a])) * dv.y -
               (v(mesh.vertices[tri.c]) - v(mesh.vertices[tri.a])) * du.y) / determinant;
    sign = determinant < 0 ? -1.f : 1.f;
  }
  const auto frame = program_frame(instance);
  tangent = program_world_vector(frame, tangent);
  tangent -= normal * glm::dot(normal, tangent);
  if (glm::dot(tangent, tangent) < 1e-12f) return none;
  tangent = glm::normalize(tangent);
  if (glm::dot(frame.x, glm::cross(frame.y, frame.z)) < 0) sign = -sign;
  // Document space flips Y and Z, which keeps the frame's handedness (two axes flip), so the
  // bitangent sign carries over.
  const auto document = program_direction(tangent);
  return core::shader::ShaderValue{document.x, document.y, document.z, sign};
}

// The tag's Mapping on the UV inputs at a hit (5.2): its static transform or, with a tag Field
// map (D5), the per-hit transform a fixed slot took from source_local_mapping.
struct ProgramUvTransform {
  float m[6];
};
SOLID_DEVICE inline ProgramUvTransform program_static_uv_transform(const Material& m) {
  ProgramUvTransform result;
  for (unsigned i = 0; i < 6; ++i) result.m[i] = m.program_mapping.transform[i];
  return result;
}
SOLID_DEVICE inline ProgramUvTransform program_uv_transform(const TransportScene& scene, Hit hit, const Material& m) {
  const auto& source = m.program_mapping;
  if (source.field_texture == ~0u) return program_static_uv_transform(m);
  ProgramUvTransform result;
  const auto local = source_local_mapping(scene, hit, source);
  for (unsigned i = 0; i < 6; ++i) result.m[i] = local.transform[i];
  return result;
}

// Texture slots of a hit (8.2): each sample's level of detail is the ray footprint times the
// density of the coordinate's base (UV set or Object position), scaled as the program says.
// A zero footprint (micro-vertex displacement) samples the finest level.
struct ProgramTextures {
  const TransportScene* scene;
  Hit hit;
  const Material* material;
  float footprint;
  ProgramUvTransform uv;
  // The path's samples: Bevel traces its probes only where they are given (the surface segment
  // of a traced path); elsewhere it keeps the shading normal (shader_bevel_probe.hpp).
  const PathSamples* samples{};
  // Where the path tracer records a traced Bevel's reach in World units: its probe sphere's
  // diameter, 2 x Radius (shader_bevel_probe.hpp). The transport then shades the hit as the
  // rounded surface the normal describes (transport_step.hpp bevel_outward).
  float* bevel_reach{};

  SOLID_DEVICE core::shader::ShaderValue bevel(const core::shader::ShaderValue& shading, float radius,
                                               std::uint32_t count) const {
    if (!samples) return shading;
    // Radius in World metres, .01 per document unit (kWorldUnitsPerPixel), as program_bevel.
    if (bevel_reach) *bevel_reach = glm::max(*bevel_reach, 2.f * radius * .01f);
    return program_bevel(*scene, hit, *samples, shading, radius, count);
  }

  SOLID_DEVICE core::shader::ShaderValue operator()(std::uint32_t slot, std::uint32_t kind,
                                                    const core::shader::ShaderValue& coordinate, float scale) const {
    const core::shader::ShaderValue white{1.f, 1.f, 1.f, 1.f};
    const auto& m = *material;
    if (slot >= m.program_map_count) return white;
    const auto& map = scene->shader_maps[m.program_maps + slot];
    if (map.texture == ~0u) return white;
    const auto texture = scene->textures[map.texture];
    float lod = 0;
    if (footprint > 0) {
      const auto& instance = scene->instances[hit.instance];
      // Texel density is the base surface's: textures stay stuck to it (diced_mesh.hpp).
      const auto base = surface_hit(scene->meshes[instance.mesh], hit);
      const auto& mesh = *base.mesh;
      const auto& world = instance.world_from_local.values;
      float density = 0;
      if (kind == SG_FOOTPRINT_POSITION) {
        // Object space is document pixels (local x program_object); one local unit spans the
        // object's scale.
        const glm::vec3 ax(world[0], world[4], world[8]), ay(world[1], world[5], world[9]),
            az(world[2], world[6], world[10]);
        const auto volume = glm::abs(glm::dot(ax, glm::cross(ay, az)));
        const auto object_scale = glm::max(1e-12f, glm::pow(volume, 1.f / 3.f));
        density = float(glm::max(texture.width, texture.height)) * glm::abs(scale) * program_object_scale(m) / object_scale;
      } else if (mesh.surface) {
        const unsigned own = kind == SG_FOOTPRINT_UV1 ? 1u : 0u;
        const unsigned set = m.program_uv_set == ~0u ? own : m.program_uv_set;
        const auto& t = uv.m;
        const auto tri = mesh.triangles[base.hit.triangle];
        const unsigned indices[3]{tri.a, tri.b, tri.c};
        for (unsigned i = 0; i < 3; ++i) {
          const auto a = indices[i];
          const auto b = indices[(i + 1) % 3];
          const auto edge = v(mesh.vertices[b]) - v(mesh.vertices[a]);
          const glm::vec3 e(world[0] * edge.x + world[1] * edge.y + world[2] * edge.z,
                            world[4] * edge.x + world[5] * edge.y + world[6] * edge.z,
                            world[8] * edge.x + world[9] * edge.y + world[10] * edge.z);
          const glm::vec2 d(mesh.surface[b].uv[set][0] - mesh.surface[a].uv[set][0],
                            mesh.surface[b].uv[set][1] - mesh.surface[a].uv[set][1]);
          const glm::vec2 texels((t[0] * d.x + t[1] * d.y) * float(texture.width),
                                 (t[3] * d.x + t[4] * d.y) * float(texture.height));
          density = glm::max(density, glm::length(texels) * glm::abs(scale) / glm::max(glm::length(e), 1e-12f));
        }
      }
      lod = glm::log2(glm::max(1e-12f, footprint * density));
    }
    const auto c = source_sample_level(texture, glm::vec2(coordinate.x, coordinate.y), map, lod);
    return core::shader::ShaderValue{c.x, c.y, c.z, c.w};
  }
};

// The inputs a segment reads (its inputs mask) at a shading point seen along `direction` (zero
// when the caller has no ray, as coverage tests and displacement do).
SOLID_DEVICE inline core::shader::ShaderInputs program_point_inputs(const Instance& instance, const ProgramPoint& point,
                                                                    glm::vec3 direction, const Material& m,
                                                                    std::uint32_t mask, const ProgramUvTransform& uv) {
  core::shader::ShaderInputs inputs;
  const auto& x = instance.world_from_local.values;
  const auto local = point.local;
  const auto world = glm::vec3(x[0] * local.x + x[1] * local.y + x[2] * local.z + x[3],
                               x[4] * local.x + x[5] * local.y + x[6] * local.z + x[7],
                               x[8] * local.x + x[9] * local.y + x[10] * local.z + x[11]);
  inputs.position_world = program_point(world);
  inputs.position_object = program_object_point(m, local);
  inputs.object_position = program_point(glm::vec3(x[3], x[7], x[11]));
  inputs.object_random = core::shader::ShaderValue{m.object_random, m.object_random, m.object_random, m.object_random};
  inputs.clone = m.program_clone;
  const auto frame = program_frame(instance);
  if (mask & ((1u << SG_INPUT_NORMAL) | (1u << SG_INPUT_FACING) | (1u << SG_INPUT_TANGENT))) {
    const auto cx = glm::cross(frame.y, frame.z), cy = glm::cross(frame.z, frame.x), cz = glm::cross(frame.x, frame.y);
    const auto handedness = glm::dot(frame.x, cx) < 0 ? -1.f : 1.f;
    const auto n = point.normal_local;
    const auto world_normal = n.x * cx + n.y * cy + n.z * cz;
    const auto length = glm::length(world_normal);
    inputs.normal = program_direction(length > 0 ? world_normal * (handedness / length) : glm::vec3(0, 0, 1));
  }
  if (mask & (1u << SG_INPUT_NORMAL_OBJECT)) {
    // The mesh's own normal, before the object's transform (Triplanar stays on the object).
    // Normals take the inverse of the Object axes.
    const auto& axes = m.program_object;
    const auto normal = point.normal_local / glm::vec3(axes[0], axes[1], axes[2]);
    const auto length = glm::length(normal);
    const auto unit = length > 0 ? normal / length : glm::vec3(0, 0, -1);
    inputs.normal_object = core::shader::ShaderValue{unit.x, unit.y, unit.z, 0.f};
  }
  if (mask & (1u << SG_INPUT_TANGENT)) {
    inputs.tangent = program_tangent(instance, point.surface, program_world_direction(inputs.normal), m);
  }
  if (mask & (1u << SG_INPUT_GENERATED)) {
    // Texture Coordinate Generated (5.3): the undisplaced surface (a diced mesh's base
    // triangle) in the mesh's own box.
    auto local = point.local;
    if (const auto* base = point.surface.mesh) {
      const auto at = point.surface.hit;
      const auto tri = base->triangles[at.triangle];
      local = (1.f - at.u - at.v) * v(base->vertices[tri.a]) + at.u * v(base->vertices[tri.b]) +
              at.v * v(base->vertices[tri.c]);
    }
    const auto object = program_object_point(m, local);
    const auto* g = m.program_generated;
    inputs.generated = core::shader::ShaderValue{object.x * g[0] + g[3], object.y * g[1] + g[4],
                                                 object.z * g[2] + g[5], 0.f};
    inputs.generated_scale = core::shader::ShaderValue{g[0], g[1], g[2], 0.f};
  }
  inputs.view_direction = program_direction(-direction);
  if (mask & ((1u << SG_INPUT_UV0) | (1u << SG_INPUT_UV1))) {
    // After the resolving tag's Mapping (5.2): its UV set override and transform.
    const auto mapped = [&](unsigned set) {
      const auto at = source_uv(*point.surface.mesh, point.surface.hit, m.program_uv_set == ~0u ? set : m.program_uv_set);
      const auto& t = uv.m;
      return core::shader::ShaderValue{t[0] * at.x + t[1] * at.y + t[2], t[3] * at.x + t[4] * at.y + t[5], 0.f, 0.f};
    };
    inputs.uv0 = mapped(0);
    inputs.uv1 = mapped(1);
  }
  return inputs;
}

// The ray that reached a shading point, for Light Path (SG_INPUT_RAY_*, Cycles semantics): its
// SG_RAY_* bits, bounce depths, the see-through surfaces crossed, and how far the ray had
// already travelled (World units) before the query that found the hit (a camera ray replayed
// from its first hit). The default is a camera ray at depth 0.
struct ProgramRay {
  std::uint32_t flags{SG_RAY_CAMERA};
  std::uint8_t depth{}, diffuse{}, glossy{}, transmission{}, transparent{};
  float travelled{};
};

SOLID_DEVICE inline core::shader::ShaderInputs program_inputs(const TransportScene& scene, Hit hit, glm::vec3 direction,
                                                              const Material& m, std::uint32_t mask,
                                                              const ProgramUvTransform& uv,
                                                              const ProgramRay& ray = {}) {
  const auto& instance = scene.instances[hit.instance];
  auto inputs = program_point_inputs(instance, program_hit_point(scene, hit), direction, m, mask, uv);
  // An Object-particle copy's particle (SG-006): Particle Info and identity Field sources.
  if (instance.particle != ~0u && scene.particles) inputs.particle = &scene.particles[instance.particle];
  // Texture Coordinate Camera and Window (5.3): the film's camera, for every ray (secondary
  // hits project through it, as Cycles' do).
  if (scene.camera) inputs.camera = &scene.camera->shading;
  if (mask & ((1u << SG_INPUT_RAY_TYPE) | (1u << SG_INPUT_RAY_DEPTH) | (1u << SG_INPUT_RAY_LENGTH))) {
    const auto flags = float(ray.flags);
    inputs.ray_type = core::shader::ShaderValue{flags, flags, flags, flags};
    inputs.ray_depth = core::shader::ShaderValue{float(ray.depth), float(ray.diffuse), float(ray.glossy),
                                                 float(ray.transmission)};
    // World units are document pixels / 100 (program_point).
    const auto length = hit.distance < 1e29f ? (ray.travelled + hit.distance) * 100.f : 0.f;
    inputs.ray_length = core::shader::ShaderValue{length, float(ray.transparent), 0.f, 0.f};
  }
  return inputs;
}

SOLID_DEVICE inline std::uint32_t program_inputs_mask(const core::shader::ShaderProgramView& view, std::uint32_t segment) {
  return core::shader::shader_segment_word(view, segment, 3u);
}

// The UV change along a World direction `d` on a base triangle (least squares in its plane),
// after the Mapping's linear part, for UV set `set`.
SOLID_DEVICE inline glm::vec2 program_uv_delta(const Instance& instance, SurfaceHit at, const Material& m,
                                               const ProgramUvTransform& uv, unsigned set, glm::vec3 d) {
  const auto& mesh = *at.mesh;
  if (!mesh.surface) return glm::vec2(0);
  const auto tri = mesh.triangles[at.hit.triangle];
  const auto frame = program_frame(instance);
  const auto f1 = program_world_vector(frame, v(mesh.vertices[tri.b]) - v(mesh.vertices[tri.a]));
  const auto f2 = program_world_vector(frame, v(mesh.vertices[tri.c]) - v(mesh.vertices[tri.a]));
  const float a = glm::dot(f1, f1), b = glm::dot(f1, f2), c = glm::dot(f2, f2);
  const float determinant = a * c - b * b;
  if (!(determinant > 1e-30f)) return glm::vec2(0);
  const float r1 = glm::dot(d, f1), r2 = glm::dot(d, f2);
  const float alpha = (c * r1 - b * r2) / determinant;
  const float beta = (a * r2 - b * r1) / determinant;
  const unsigned own = m.program_uv_set == ~0u ? set : m.program_uv_set;
  const auto& sa = mesh.surface[tri.a];
  const auto& sb = mesh.surface[tri.b];
  const auto& sc = mesh.surface[tri.c];
  const glm::vec2 d1(sb.uv[own][0] - sa.uv[own][0], sb.uv[own][1] - sa.uv[own][1]);
  const glm::vec2 d2(sc.uv[own][0] - sa.uv[own][0], sc.uv[own][1] - sa.uv[own][1]);
  const auto raw = alpha * d1 + beta * d2;
  const auto& t = uv.m;
  return glm::vec2(t[0] * raw.x + t[1] * raw.y, t[3] * raw.x + t[4] * raw.y);
}

// Bump offsets (SG_INPUT_BUMP_*, SG-007): one ray footprint (World units) along two directions
// in the plane of the triangle the ray met (the displaced micro-triangle on a diced mesh), as
// World, Object and UV deltas. Without a footprint they stay zero: the Bump node then returns
// its Normal input unchanged.
SOLID_DEVICE inline void program_bump_offsets(const TransportScene& scene, Hit hit, float footprint, const Material& m,
                                              const ProgramUvTransform& uv, core::shader::ShaderInputs& inputs) {
  if (!(footprint > 0)) return;
  const auto& instance = scene.instances[hit.instance];
  const auto& mesh = scene.meshes[instance.mesh];
  const auto tri = mesh.triangles[hit.triangle];
  const auto frame = program_frame(instance);
  const auto e1 = program_world_vector(frame, v(mesh.vertices[tri.b]) - v(mesh.vertices[tri.a]));
  const auto e2 = program_world_vector(frame, v(mesh.vertices[tri.c]) - v(mesh.vertices[tri.a]));
  const auto n = glm::cross(e1, e2);
  if (!(glm::dot(n, n) > 1e-30f) || !(glm::dot(e1, e1) > 1e-30f)) return;
  const auto along_x = glm::normalize(e1);
  const auto along_y = glm::normalize(glm::cross(n, along_x));
  const auto cx = glm::cross(frame.y, frame.z), cy = glm::cross(frame.z, frame.x), cz = glm::cross(frame.x, frame.y);
  const float determinant = glm::dot(frame.x, cx);
  const auto surface = surface_hit(mesh, hit);
  const auto offsets = [&](glm::vec3 direction, core::shader::ShaderValue& world, core::shader::ShaderValue& object,
                           core::shader::ShaderValue& uvs) {
    const auto delta = direction * footprint;
    world = program_point(delta);
    if (glm::abs(determinant) > 1e-30f) {
      object = program_object_point(
          m, glm::vec3(glm::dot(cx, delta), glm::dot(cy, delta), glm::dot(cz, delta)) / determinant);
    }
    const auto uv0 = program_uv_delta(instance, surface, m, uv, 0u, delta);
    const auto uv1 = program_uv_delta(instance, surface, m, uv, 1u, delta);
    uvs = core::shader::ShaderValue{uv0.x, uv0.y, uv1.x, uv1.y};
  };
  offsets(along_x, inputs.bump_dx_world, inputs.bump_dx_object, inputs.bump_dx_uv);
  offsets(along_y, inputs.bump_dy_world, inputs.bump_dy_object, inputs.bump_dy_uv);
}

// Wireframe (SG_INPUT_WIREFRAME): the distances from the hit to the edges of its triangle (a
// diced mesh's base triangle), in World document units and in pixels of the ray footprint
// (World units per pixel). Without a footprint (shadow and coverage queries) the pixel size is
// unknown: z stays 0 and the pixel distances are infinite, so Pixels lines do not show there.
SOLID_DEVICE inline void program_wireframe(const TransportScene& scene, Hit hit, float footprint,
                                           core::shader::ShaderInputs& inputs) {
  const auto& instance = scene.instances[hit.instance];
  const auto at = surface_hit(scene.meshes[instance.mesh], hit);
  const auto& mesh = *at.mesh;
  const auto tri = mesh.triangles[at.hit.triangle];
  const auto frame = program_frame(instance);
  // Edge k runs from corner k to corner k + 1; document units are World units x 100.
  const glm::vec3 edges[3] = {
      program_world_vector(frame, v(mesh.vertices[tri.b]) - v(mesh.vertices[tri.a])) * 100.f,
      program_world_vector(frame, v(mesh.vertices[tri.c]) - v(mesh.vertices[tri.b])) * 100.f,
      program_world_vector(frame, v(mesh.vertices[tri.a]) - v(mesh.vertices[tri.c])) * 100.f};
  const float area = glm::length(glm::cross(edges[0], -edges[2]));
  if (!(area > 0.f)) return;
  const float weights[3] = {1.f - at.hit.u - at.hit.v, at.hit.u, at.hit.v};
  const float pixel = footprint > 0.f ? footprint * 100.f : 0.f;
  const std::uint32_t hidden = mesh.hidden_edges ? mesh.hidden_edges[at.hit.triangle] : 0u;
  core::shader::ShaderValue every{1e30f, 1e30f, pixel, 1.f};
  core::shader::ShaderValue polygon{1e30f, 1e30f, pixel, 1.f};
  bool visible = false;
  for (unsigned edge = 0; edge < 3; ++edge) {
    const float length = glm::length(edges[edge]);
    if (!(length > 0.f)) continue;
    // The height of the triangle over this edge times the opposite corner's weight.
    const float distance = glm::max(weights[(edge + 2) % 3], 0.f) * area / length;
    const float pixels = pixel > 0.f ? distance / pixel : 1e30f;
    every.x = glm::min(every.x, distance);
    every.y = glm::min(every.y, pixels);
    if (!(hidden & (1u << edge))) {
      polygon.x = glm::min(polygon.x, distance);
      polygon.y = glm::min(polygon.y, pixels);
      visible = true;
    }
  }
  inputs.wireframe[SG_WIREFRAME_ALL] = every;
  inputs.wireframe[SG_WIREFRAME_POLYGON] = visible ? polygon : core::shader::ShaderValue{};
}

// The `opacity` segment: the Opacity output at a hit, or `fallback` when the segment does
// not write it (a constant Opacity is already in the material).
SOLID_DEVICE inline float program_opacity(const TransportScene& scene, Hit hit, const Material& m, float fallback,
                                          float footprint = 0, const ProgramRay& ray = {}) {
  const auto view = program_view(scene, m);
  // The compiler writes the segment's Opacity only when it varies; a constant one is `fallback`.
  if (core::shader::shader_segment_word(view, SG_SEGMENT_OPACITY, 4u + SG_OUTPUT_OPACITY) == SG_OUTPUT_NONE) {
    return fallback;
  }
  core::shader::ShaderOutputs outputs;
  const auto mask = program_inputs_mask(view, SG_SEGMENT_OPACITY);
  const auto uv = program_uv_transform(scene, hit, m);
  auto inputs = program_inputs(scene, hit, glm::vec3(0), m, mask, uv, ray);
  if (mask & (1u << SG_INPUT_WIREFRAME)) program_wireframe(scene, hit, footprint, inputs);
  core::shader::run_shader_segment(view, SG_SEGMENT_OPACITY, inputs, outputs,
                                   ProgramTextures{&scene, hit, &m, footprint, uv});
  return outputs.written[SG_OUTPUT_OPACITY] ? outputs.value[SG_OUTPUT_OPACITY].x : fallback;
}

// The interpreter for the surface and displacement segments, out of line on CUDA: inlined,
// each call site would become a copy of the whole interpreter and stall ptxas (the sm_100
// cubin). Keep every surface and displacement run on this one function.
#if defined(__CUDACC__)
#define SOLID_PROGRAM_RUN __device__ __noinline__
#else
#define SOLID_PROGRAM_RUN inline
#endif
SOLID_PROGRAM_RUN void run_program_segment(const core::shader::ShaderProgramView& view, std::uint32_t segment,
                                           const core::shader::ShaderInputs& inputs, core::shader::ShaderOutputs& outputs,
                                           const ProgramTextures& textures) {
  core::shader::run_shader_segment(view, segment, inputs, outputs, textures);
}
#undef SOLID_PROGRAM_RUN

// The `surface` segment applied to a material: Base Color and Emission from linear Rec.709
// into the rendering space, clamped where scattering needs it; Opacity through the alpha
// mode; Normal (World) returned in `normal` when written (Normal Map and Bump nodes), Coat
// Normal in `coat_normal` likewise. A Bevel
// that traced its probes raises `bevel_reach` (ProgramTextures::bevel_reach).
SOLID_DEVICE inline void apply_program(const TransportScene& scene, Hit hit, glm::vec3 direction, ShadingMaterial& shading,
                                       glm::vec3* normal, float footprint = 0, const ProgramRay& ray = {},
                                       const PathSamples* samples = nullptr, float* bevel_reach = nullptr,
                                       glm::vec3* coat_normal = nullptr) {
  const auto& instance = scene.instances[hit.instance];
  const auto& m = scene.materials[instance.material];
  if (m.program == ~0u) {
    return;
  }
  const auto view = program_view(scene, m);
  const auto mask = program_inputs_mask(view, SG_SEGMENT_SURFACE);
  const auto uv = program_uv_transform(scene, hit, m);
  auto inputs = program_inputs(scene, hit, direction, m, mask, uv, ray);
  constexpr std::uint32_t bump_inputs = (1u << SG_INPUT_BUMP_DX_WORLD) | (1u << SG_INPUT_BUMP_DY_WORLD) |
                                        (1u << SG_INPUT_BUMP_DX_OBJECT) | (1u << SG_INPUT_BUMP_DY_OBJECT) |
                                        (1u << SG_INPUT_BUMP_DX_UV) | (1u << SG_INPUT_BUMP_DY_UV);
  if (mask & bump_inputs) program_bump_offsets(scene, hit, footprint, m, uv, inputs);
  if (mask & (1u << SG_INPUT_WIREFRAME)) program_wireframe(scene, hit, footprint, inputs);
  core::shader::ShaderOutputs outputs;
  run_program_segment(view, SG_SEGMENT_SURFACE, inputs, outputs,
                      ProgramTextures{&scene, hit, &m, footprint, uv, samples, bevel_reach});
  const auto& out = outputs.value;
  const auto clamp01 = [](float value) { return glm::clamp(value, 0.f, 1.f); };
  if (outputs.written[SG_OUTPUT_BASE_COLOR]) {
    // The mesh's vertex color multiplies Base Color, as glTF's COLOR_0 does (1 without one).
    const auto vertex = glm::vec3(source_color(scene.meshes[instance.mesh], hit));
    const auto base = source_working(m, glm::vec3(out[SG_OUTPUT_BASE_COLOR].x, out[SG_OUTPUT_BASE_COLOR].y,
                                                  out[SG_OUTPUT_BASE_COLOR].z) * vertex) * v(instance.tint);
    shading.color = pod(glm::clamp(base, glm::vec3(0), glm::vec3(1)));
  }
  if (outputs.written[SG_OUTPUT_EMISSION]) {
    shading.emission = pod(source_working(m, glm::max(glm::vec3(out[SG_OUTPUT_EMISSION].x, out[SG_OUTPUT_EMISSION].y,
                                                                 out[SG_OUTPUT_EMISSION].z), glm::vec3(0))));
  }
  if (outputs.written[SG_OUTPUT_METALLIC]) shading.metalness = clamp01(out[SG_OUTPUT_METALLIC].x);
  if (outputs.written[SG_OUTPUT_ROUGHNESS]) shading.roughness = clamp01(out[SG_OUTPUT_ROUGHNESS].x);
  if (outputs.written[SG_OUTPUT_COAT]) shading.coat = clamp01(out[SG_OUTPUT_COAT].x);
  if (outputs.written[SG_OUTPUT_TRANSMISSION]) shading.transmission = clamp01(out[SG_OUTPUT_TRANSMISSION].x);
  if (outputs.written[SG_OUTPUT_SUBSURFACE]) shading.subsurface_weight = clamp01(out[SG_OUTPUT_SUBSURFACE].x);
  if (outputs.written[SG_OUTPUT_IOR]) shading.ior = glm::clamp(out[SG_OUTPUT_IOR].x, 1.f, 3.f);
  if (outputs.written[SG_OUTPUT_OCCLUSION]) shading.occlusion = clamp01(out[SG_OUTPUT_OCCLUSION].x);
  // OpenPBR geometry_opacity, whatever the viewport's Alpha Mode (source_opacity).
  if (outputs.written[SG_OUTPUT_OPACITY]) shading.opacity = instance.opacity * clamp01(out[SG_OUTPUT_OPACITY].x);
  if (normal && outputs.written[SG_OUTPUT_NORMAL]) {
    const auto n = program_world_direction(out[SG_OUTPUT_NORMAL]);
    const auto length = glm::length(n);
    if (length > 0) *normal = n / length;
  }
  if (coat_normal && outputs.written[SG_OUTPUT_COAT_NORMAL]) {
    const auto n = program_world_direction(out[SG_OUTPUT_COAT_NORMAL]);
    const auto length = glm::length(n);
    if (length > 0) *coat_normal = n / length;
  }
}

}  // namespace vecto::solid
