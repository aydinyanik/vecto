#pragma once
// Displacement of a diced mesh's micro-vertices (shader-graph.md SG-007 "Dicing", step 5),
// shared by the CUDA kernels (shading_kernel.cu) and the Embree tracer (cpu_displacement.cpp).
// Each micro-vertex keeps its base triangle and barycentric position; the Material's
// `displacement` segment runs there with the base surface's inputs and the vertex moves by
// (D - midlevel) * scale along the smooth base normal (the mean of the adjacent sides' normals
// on shared corners and edges, so hard edges and UV seams do not tear). The displaced normal
// comes from the same segment run at two more points one micro-edge away (finite differences):
// every vertex is independent and deterministic.
#include "transport.hpp"
#include "micro_displacement_job.hpp"

namespace vecto::solid {

SOLID_DEVICE inline glm::vec3 base_point(const MeshView& mesh, std::uint32_t triangle, glm::vec3 w) {
  const auto t = mesh.triangles[triangle];
  return w.x * v(mesh.vertices[t.a]) + w.y * v(mesh.vertices[t.b]) + w.z * v(mesh.vertices[t.c]);
}

// The base surface's smooth object-space normal (unit), or its face normal without normals.
SOLID_DEVICE inline glm::vec3 base_normal(const MeshView& mesh, std::uint32_t triangle, glm::vec3 w) {
  const auto t = mesh.triangles[triangle];
  glm::vec3 n = glm::cross(v(mesh.vertices[t.b]) - v(mesh.vertices[t.a]), v(mesh.vertices[t.c]) - v(mesh.vertices[t.a]));
  if (mesh.normals) {
    const auto normals = mesh.normal_triangles ? mesh.normal_triangles[triangle] : t;
    const auto smooth = w.x * v(mesh.normals[normals.a]) + w.y * v(mesh.normals[normals.b]) +
                        w.z * v(mesh.normals[normals.c]);
    if (glm::dot(smooth, smooth) > 1e-30f) n = smooth;
  }
  const float length = glm::length(n);
  return length > 0.f && length - length == 0.f ? n / length : glm::vec3(0.f);
}

// Micro-triangle `index`: its three micro-vertices and its patch (binary search over the
// patches' first micro-triangles).
SOLID_DEVICE inline void dice_micro_triangle(const MicroDisplacement& job, std::uint32_t index) {
  std::uint32_t low = 0, high = job.pattern.patch_count;
  while (high - low > 1u) {
    const std::uint32_t middle = (low + high) / 2u;
    if (job.pattern.patches[middle].first_triangle <= index) {
      low = middle;
    } else {
      high = middle;
    }
  }
  const DicingPatch& patch = job.pattern.patches[low];
  const glm::uvec3 corners = micro_triangle(job.pattern, patch, index - patch.first_triangle);
  job.triangles[index] = Triangle{corners.x, corners.y, corners.z};
  job.triangle_patch[index] = low;
}

// The displacement segment's value at a base point, `midlevel` where it writes nothing or
// gives no finite number.
SOLID_DEVICE inline float displacement_at(const MicroDisplacement& job, std::uint32_t triangle, glm::vec3 w,
                                          glm::vec3 normal) {
  const auto& m = job.scene.materials[job.material];
  Hit hit;
  hit.instance = 0;
  hit.triangle = triangle;
  hit.u = w.y;
  hit.v = w.z;
  ProgramPoint point;
  point.local = base_point(job.base, triangle, w);
  point.normal_local = normal;
  point.surface = SurfaceHit{&job.base, hit};
  const auto view = program_view(job.scene, m);
  const auto mask = program_inputs_mask(view, SG_SEGMENT_DISPLACEMENT);
  // The tag's static Mapping: a Field-driven Mapping needs a camera hit (decision D5).
  const auto uv = program_static_uv_transform(m);
  const auto inputs = program_point_inputs(job.instance, point, glm::vec3(0.f), m, mask, uv);
  core::shader::ShaderOutputs outputs;
  run_program_segment(view, SG_SEGMENT_DISPLACEMENT, inputs, outputs, ProgramTextures{&job.scene, hit, &m, 0.f, uv});
  const float value = outputs.written[SG_OUTPUT_DISPLACEMENT] ? outputs.value[SG_OUTPUT_DISPLACEMENT].x : job.midlevel;
  // x - x is 0 only for a finite x (NaN and infinity give NaN).
  return value - value == 0.f ? value : job.midlevel;
}

SOLID_DEVICE inline void displace_micro_vertex(const MicroDisplacement& job, std::uint32_t id) {
  const MicroVertexSource source = describe_micro_vertex(job.pattern, id);
  const std::uint32_t triangle = source.triangle;
  const glm::vec3 w = source.barycentric;
  // Displacement direction: the mean of the sides' smooth normals on shared points.
  glm::vec3 direction(0.f);
  for (std::uint32_t side = 0; side < source.side_count; ++side) {
    const DicingSide& at = job.pattern.sides[source.side_first + side];
    direction += base_normal(job.base, at.triangle, dicing_side_barycentric(at, source.side_t));
  }
  if (!(glm::dot(direction, direction) > 1e-12f)) direction = base_normal(job.base, triangle, w);
  const float length = glm::length(direction);
  direction = length > 0.f ? direction / length : glm::vec3(0.f);
  // The point and two more one micro-edge away along the base triangle's edges.
  const float step = job.triangle_steps[triangle];
  const glm::vec3 points[3]{w, w + step * glm::vec3(-1.f, 1.f, 0.f), w + step * glm::vec3(-1.f, 0.f, 1.f)};
  glm::vec3 moved[3];
  for (unsigned run = 0; run < 3u; ++run) {
    const float value = displacement_at(job, triangle, points[run], direction);
    moved[run] = base_point(job.base, triangle, points[run]) + direction * ((value - job.midlevel) * job.scale);
  }
  glm::vec3 normal = glm::cross(moved[1] - moved[0], moved[2] - moved[0]);
  const float normal_length = glm::length(normal);
  normal = normal_length > 0.f && normal_length - normal_length == 0.f ? normal / normal_length : direction;
  job.positions[id] = pod(moved[0]);
  job.normals[id] = pod(normal);
}

}  // namespace vecto::solid
