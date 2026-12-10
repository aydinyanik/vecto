#pragma once

// The path tracer's Bevel probes (docs/features/shader-graph.md 5.4, SG_OP_BEVEL): Cycles'
// svm_bevel (vecto/core/shader_bevel.hpp) with probe rays traced through the shaded mesh's own
// BevelBvh in its local space, so only the shaded object is found (Cycles' local intersection).
// CUDA and the CPU renderer share this code; on CUDA program_bevel is one out-of-line function
// so the interpreter's single call site stays small for ptxas.

#include "bevel_bvh.hpp"
#include "vecto/core/shader_bevel.hpp"

namespace vecto::solid {

namespace bevel_probe {

namespace sb = core::shader::bevel;

SOLID_DEVICE inline sb::Vec to_bevel(glm::vec3 v) {
  return sb::vec(v.x, v.y, v.z);
}
SOLID_DEVICE inline glm::vec3 to_glm(sb::Vec v) {
  return glm::vec3(v.x, v.y, v.z);
}

// The instance's World frame: the linear part by columns, its cofactor rows (World normals and
// the inverse), the determinant and the translation.
struct Frame {
  glm::vec3 x, y, z, cx, cy, cz, translation;
  float determinant;
};
SOLID_DEVICE inline Frame frame(const Instance& instance) {
  const auto& m = instance.world_from_local.values;
  Frame f;
  f.x = glm::vec3(m[0], m[4], m[8]);
  f.y = glm::vec3(m[1], m[5], m[9]);
  f.z = glm::vec3(m[2], m[6], m[10]);
  f.cx = glm::cross(f.y, f.z);
  f.cy = glm::cross(f.z, f.x);
  f.cz = glm::cross(f.x, f.y);
  f.translation = glm::vec3(m[3], m[7], m[11]);
  f.determinant = glm::dot(f.x, f.cx);
  return f;
}
SOLID_DEVICE inline glm::vec3 world_point(const Frame& f, glm::vec3 local) {
  return local.x * f.x + local.y * f.y + local.z * f.z + f.translation;
}
// A local normal in World, unit, facing as the shading inputs' normals do (handedness).
SOLID_DEVICE inline glm::vec3 world_normal(const Frame& f, glm::vec3 local) {
  const auto n = local.x * f.cx + local.y * f.cy + local.z * f.cz;
  const auto length = glm::length(n);
  if (!(length > 0)) return glm::vec3(0);
  return n * ((f.determinant < 0 ? -1.f : 1.f) / length);
}
// A World vector in local space (the inverse's rows are the cofactor rows over the determinant).
SOLID_DEVICE inline glm::vec3 local_vector(const Frame& f, glm::vec3 world) {
  return glm::vec3(glm::dot(f.cx, world), glm::dot(f.cy, world), glm::dot(f.cz, world)) / f.determinant;
}

SOLID_DEVICE inline bool box_hit(const BevelNode& node, glm::vec3 origin, glm::vec3 inverse, float limit) {
  float entry = 0.f;
  float exit = limit;
  for (int axis = 0; axis < 3; ++axis) {
    const float t0 = (node.lower[axis] - origin[axis]) * inverse[axis];
    const float t1 = (node.upper[axis] - origin[axis]) * inverse[axis];
    entry = glm::max(entry, glm::min(t0, t1));
    exit = glm::min(exit, glm::max(t0, t1));
  }
  return entry <= exit;
}

// Every triangle of `mesh` the probe meets along origin + t * direction (World), 0 <= t <= limit.
SOLID_DEVICE inline void local_hits(const MeshView& mesh, const Frame& f, glm::vec3 origin, glm::vec3 direction,
                                    float limit, std::uint32_t& lcg, sb::Hits& hits) {
  // Local space keeps the World distance parameter: o + t d maps to Minv(o - T) + t Minv d.
  const auto o = local_vector(f, origin - f.translation);
  const auto d = local_vector(f, direction);
  const glm::vec3 inverse(1.f / d.x, 1.f / d.y, 1.f / d.z);
  std::uint32_t stack[kBevelMaxDepth];
  std::uint32_t depth = 0;
  std::uint32_t node_index = 0;
  for (;;) {
    const auto& node = mesh.bevel_nodes[node_index];
    if (box_hit(node, o, inverse, limit)) {
      if (node.count == 0u) {
        if (depth < kBevelMaxDepth) stack[depth++] = node.first;
        node_index = node_index + 1u;
        continue;
      }
      for (std::uint32_t k = 0; k < node.count; ++k) {
        const auto triangle_index = mesh.bevel_triangles[node.first + k];
        const auto triangle = mesh.triangles[triangle_index];
        const auto a = v(mesh.vertices[triangle.a]);
        const auto e1 = v(mesh.vertices[triangle.b]) - a;
        const auto e2 = v(mesh.vertices[triangle.c]) - a;
        // Moller-Trumbore, both sides.
        const auto p = glm::cross(d, e2);
        const float det = glm::dot(e1, p);
        if (det == 0.f) continue;
        const float inverse_det = 1.f / det;
        const auto s = o - a;
        const float u = glm::dot(s, p) * inverse_det;
        if (u < 0.f || u > 1.f) continue;
        const auto q = glm::cross(s, e1);
        const float w = glm::dot(d, q) * inverse_det;
        if (w < 0.f || u + w > 1.f) continue;
        const float t = glm::dot(e2, q) * inverse_det;
        if (t < 0.f || t > limit) continue;
        sb::Hit hit;
        hit.position = to_bevel(origin + direction * t);
        const auto geometric = world_normal(f, glm::cross(e1, e2));
        hit.geometric = to_bevel(geometric);
        auto smooth = geometric;
        if (mesh.normals) {
          const auto normals = mesh.normal_triangles ? mesh.normal_triangles[triangle_index] : triangle;
          const auto local = (1.f - u - w) * v(mesh.normals[normals.a]) + u * v(mesh.normals[normals.b]) +
                             w * v(mesh.normals[normals.c]);
          const auto interpolated = world_normal(f, local);
          if (glm::dot(interpolated, interpolated) > 0) smooth = interpolated;
        }
        hit.normal = to_bevel(smooth);
        sb::keep_hit(hits, hit, lcg);
      }
    }
    if (depth == 0u) break;
    node_index = stack[--depth];
  }
}

}  // namespace bevel_probe

#if defined(__CUDACC__)
#define SOLID_BEVEL_FN __device__ __noinline__
#else
#define SOLID_BEVEL_FN inline
#endif
// The rounded-edge normal (document directions) at `hit` for the shading normal `shading`
// (document directions), `radius` in document units and `count` probe samples, drawn from the
// path's own Bevel sample domain so the estimate converges over samples. A mesh without a probe
// hierarchy (a diced, displaced mesh) or a degenerate transform keeps `shading`.
SOLID_BEVEL_FN core::shader::ShaderValue program_bevel(const TransportScene& scene, Hit hit, const PathSamples& samples,
                                                       const core::shader::ShaderValue& shading, float radius,
                                                       std::uint32_t count) {
  namespace sb = core::shader::bevel;
  const auto& instance = scene.instances[hit.instance];
  const auto& mesh = scene.meshes[instance.mesh];
  const auto f = bevel_probe::frame(instance);
  if (!mesh.bevel_nodes || !(glm::abs(f.determinant) > 1e-30f) || !(radius > 0)) return shading;
  const auto triangle = mesh.triangles[hit.triangle];
  const auto a = v(mesh.vertices[triangle.a]);
  const auto b = v(mesh.vertices[triangle.b]);
  const auto c = v(mesh.vertices[triangle.c]);
  const auto local = (1.f - hit.u - hit.v) * a + hit.u * b + hit.v * c;
  const auto point = bevel_probe::world_point(f, local);
  const auto geometric = bevel_probe::world_normal(f, glm::cross(b - a, c - a));
  // Document directions are World ones with Y and Z flipped (shader_program_shading.hpp).
  const auto normal = glm::vec3(shading.x, -shading.y, -shading.z);
  if (!(glm::dot(geometric, geometric) > 0) || !(glm::dot(normal, normal) > 0)) return shading;
  const auto probe = [&](sb::Vec origin, sb::Vec direction, float limit, std::uint32_t& lcg, sb::Hits& hits) {
    bevel_probe::local_hits(mesh, f, bevel_probe::to_glm(origin), bevel_probe::to_glm(direction), limit, lcg, hits);
  };
  const auto random = [&](std::uint32_t sample, float& u, float& v0) {
    const auto group = samples.group(SampleDomain::bevel, sample);
    u = group.value(0);
    v0 = group.value(1);
  };
  const auto seed = samples.group(SampleDomain::bevel, sb::kMaxSamples);
  const auto lcg = std::uint32_t(seed.value(0) * 16777216.f) ^ 0x64c6a40eu;
  // The radius in World metres: .01 per document unit (kWorldUnitsPerPixel).
  const auto rounded = sb::rounded_normal(probe, random, bevel_probe::to_bevel(point), bevel_probe::to_bevel(geometric),
                                          bevel_probe::to_bevel(glm::normalize(normal)), radius * .01f, count, lcg);
  return core::shader::ShaderValue{rounded.x, -rounded.y, -rounded.z, 0.f};
}
#undef SOLID_BEVEL_FN

}  // namespace vecto::solid
