#include "dicing_mesh.hpp"

#if defined(VECTO_GLTF_DICING)
#include "solid/render/dicing_plan.hpp"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#endif

namespace vecto::renderer::gltf {

#if defined(VECTO_GLTF_DICING)
namespace {

glm::mat4 matrix(const std::array<float,16>& columns) {
  glm::mat4 result(1.0f);
  for (int column = 0; column < 4; ++column) {
    for (int row = 0; row < 4; ++row) {
      result[column][row] = columns[std::size_t(column * 4 + row)];
    }
  }
  return result;
}

glm::vec3 vec3(const std::array<float,3>& value) {
  return {value[0], value[1], value[2]};
}

glm::vec2 vec2(const std::array<float,2>& value) {
  return {value[0], value[1]};
}

// The three base vertices of a base triangle.
struct Corners final {
  const core::GltfVertex* v[3]{};
};

Corners corners(const core::GltfPrimitive& base, std::uint32_t triangle) {
  Corners result;
  for (std::size_t k = 0; k < 3; ++k) {
    result.v[k] = &base.vertices[base.indices[std::size_t(triangle) * 3 + k]];
  }
  return result;
}

glm::vec3 interpolate_normal(const Corners& c, glm::vec3 b) {
  return vec3(c.v[0]->normal) * b.x + vec3(c.v[1]->normal) * b.y + vec3(c.v[2]->normal) * b.z;
}

glm::vec3 face_normal(const Corners& c) {
  const glm::vec3 p0 = vec3(c.v[0]->position);
  return glm::cross(vec3(c.v[1]->position) - p0, vec3(c.v[2]->position) - p0);
}

glm::vec3 unit_or(glm::vec3 value, glm::vec3 fallback) {
  const float length = glm::length(value);
  return length > 0.0f && std::isfinite(length) ? value / length : fallback;
}

// The displacement direction of a micro-vertex: the canonical triangle's smooth normal inside
// a base triangle, the mean of the adjacent sides' smooth normals on a shared corner or edge
// (so welded points move together across hard edges and UV seams).
glm::vec3 direction(const core::GltfPrimitive& base, const solid::DicingPlan& plan,
                    const solid::MicroVertexSource& source) {
  const Corners canonical = corners(base, source.triangle);
  const glm::vec3 fallback = unit_or(face_normal(canonical), glm::vec3(0.0f, 1.0f, 0.0f));
  if (source.side_count == 0u) {
    return unit_or(interpolate_normal(canonical, source.barycentric), fallback);
  }
  glm::vec3 sum(0.0f);
  for (std::uint32_t i = 0; i < source.side_count; ++i) {
    const auto& side = plan.sides[source.side_first + i];
    const glm::vec3 b = solid::dicing_side_barycentric(side, source.side_t);
    sum += unit_or(interpolate_normal(corners(base, side.triangle), b), glm::vec3(0.0f));
  }
  return unit_or(sum, fallback);
}

// Micro-edge length (base local units) of every patch: its longest edge over its level.
std::vector<float> patch_steps(const solid::DicingInput& input, const solid::DicingPlan& plan) {
  std::vector<float> steps(plan.patches.size());
  for (std::size_t i = 0; i < plan.patches.size(); ++i) {
    const auto& patch = plan.patches[i];
    glm::vec3 p[3];
    for (int k = 0; k < 3; ++k) {
      p[k] = solid::dicing_base_position(input, patch.triangle, patch.corner_barycentrics[k]);
    }
    const float longest = std::max({glm::length(p[1] - p[0]), glm::length(p[2] - p[1]), glm::length(p[0] - p[2])});
    steps[i] = longest / float(std::max(1u, patch.level));
  }
  return steps;
}

void include_bounds(core::GltfBounds& bounds, const std::array<float,3>& p) {
  for (std::size_t axis = 0; axis < 3; ++axis) {
    if (!bounds.valid) {
      bounds.minimum[axis] = bounds.maximum[axis] = p[axis];
    } else {
      bounds.minimum[axis] = std::min(bounds.minimum[axis], double(p[axis]));
      bounds.maximum[axis] = std::max(bounds.maximum[axis], double(p[axis]));
    }
  }
}

}  // namespace

bool dicing_available() noexcept {
  return true;
}

DicedPrimitive dice_primitive(const DicingRequest& request, const DicingCameraView& view) {
  DicedPrimitive result;
  result.requested_rate = request.rate;
  result.effective_rate = request.rate;
  if (!request.primitive || request.primitive->indices.size() < 3) {
    result.fits = false;
    return result;
  }
  const auto& base = *request.primitive;
  std::vector<glm::vec3> positions(base.vertices.size());
  for (std::size_t i = 0; i < positions.size(); ++i) {
    positions[i] = vec3(base.vertices[i].position);
  }
  solid::DicingInput input;
  input.positions = positions.data();
  input.position_count = std::uint32_t(positions.size());
  input.indices = base.indices.data();
  input.index_count = std::uint32_t(base.indices.size() / 3 * 3);
  for (const auto& transform : request.world_from_local) {
    input.world_from_local.push_back(matrix(transform));
  }
  input.camera.clip_from_world = matrix(view.clip_from_world);
  input.camera.film_width = float(std::max(1u, view.width));
  input.camera.film_height = float(std::max(1u, view.height));
  input.camera.position = vec3(view.position);
  input.camera.orthographic = view.orthographic;
  input.rate = request.rate;
  input.byte_budget = request.byte_budget;
  input.bytes_per_micro_vertex =
      kDicedBytesPerVertex + std::uint32_t(base.morphs.size()) * kDicedBytesPerMorphVertex;
  input.bytes_per_micro_triangle = kDicedBytesPerTriangle;

  const auto plan = solid::plan_dicing(input);
  result.effective_rate = plan.effective_rate;
  result.limited_by_memory = plan.limited_by_memory;
  result.fits = plan.fits;
  if (!plan.fits) {
    return result;
  }
  const auto micro = solid::expand_dicing(plan);
  const std::size_t count = micro.vertices.size();

  // Each vertex steps one micro-edge of the finest patch it belongs to.
  const auto by_patch = patch_steps(input, plan);
  std::vector<float> step(count, std::numeric_limits<float>::infinity());
  for (std::size_t t = 0; t < micro.triangle_patch.size(); ++t) {
    const float patch_step = by_patch[micro.triangle_patch[t]];
    for (std::size_t k = 0; k < 3; ++k) {
      auto& value = step[micro.indices[t * 3 + k]];
      value = std::min(value, patch_step);
    }
  }

  auto& out = result.primitive;
  out.has_tangents = base.has_tangents;
  out.has_skin_attributes = base.has_skin_attributes;
  out.uv_sets = base.uv_sets;
  out.material = base.material;
  out.morph_extent = base.morph_extent;
  out.vertices.resize(count);

  // Micro-triangles grouped by base triangle (a counting sort keeps each group's order).
  const std::size_t base_triangles = input.index_count / 3;
  const std::size_t micro_triangles = micro.triangle_patch.size();
  auto& offsets = result.triangle_offsets;
  offsets.assign(base_triangles + 1, 0);
  for (std::size_t t = 0; t < micro_triangles; ++t) {
    ++offsets[plan.patches[micro.triangle_patch[t]].triangle + 1];
  }
  for (std::size_t t = 0; t < base_triangles; ++t) {
    offsets[t + 1] += offsets[t];
  }
  out.indices.resize(micro_triangles * 3);
  std::vector<std::uint32_t> next(offsets.begin(), offsets.end() - 1);
  for (std::size_t t = 0; t < micro_triangles; ++t) {
    const std::uint32_t slot = next[plan.patches[micro.triangle_patch[t]].triangle]++;
    for (std::size_t k = 0; k < 3; ++k) {
      out.indices[std::size_t(slot) * 3 + k] = micro.indices[t * 3 + k];
    }
  }

  // Morph deltas are linear over the base triangle like the positions they move.
  out.morphs.resize(base.morphs.size());
  for (std::size_t target = 0; target < base.morphs.size(); ++target) {
    const auto& from = base.morphs[target];
    auto& to = out.morphs[target];
    if (!from.position.empty()) {
      to.position.assign(count, {});
    }
    if (!from.normal.empty()) {
      to.normal.assign(count, {});
    }
    if (!from.tangent.empty()) {
      to.tangent.assign(count, {});
    }
  }
  const auto interpolate = [&](const std::vector<std::array<float,3>>& from,
                               std::vector<std::array<float,3>>& to, std::size_t vertex,
                               const Corners& c, const float* weights) {
    if (from.empty()) {
      return;
    }
    for (std::size_t k = 0; k < 3; ++k) {
      const auto& delta = from[std::size_t(c.v[k] - base.vertices.data())];
      for (std::size_t axis = 0; axis < 3; ++axis) {
        to[vertex][axis] += delta[axis] * weights[k];
      }
    }
  };
  result.steps.resize(count);
  for (std::size_t i = 0; i < count; ++i) {
    const auto& source = micro.vertices[i];
    const Corners c = corners(base, source.triangle);
    const glm::vec3 b = source.barycentric;
    const float weights[3] = {b.x, b.y, b.z};
    auto& vertex = out.vertices[i];
    vertex = core::GltfVertex{};
    vertex.tangent = {0, 0, 0, 0};
    vertex.color = {0, 0, 0, 0};
    vertex.uv = {};
    std::size_t dominant = 0;
    for (std::size_t k = 0; k < 3; ++k) {
      const auto& corner = *c.v[k];
      const float w = weights[k];
      if (w > weights[dominant]) {
        dominant = k;
      }
      for (std::size_t axis = 0; axis < 3; ++axis) {
        vertex.position[axis] += corner.position[axis] * w;
        vertex.tangent[axis] += corner.tangent[axis] * w;
      }
      for (std::size_t channel = 0; channel < 4; ++channel) {
        vertex.color[channel] += corner.color[channel] * w;
      }
      for (std::size_t set = 0; set < 2; ++set) {
        vertex.uv[set][0] += corner.uv[set][0] * w;
        vertex.uv[set][1] += corner.uv[set][1] * w;
      }
    }
    // Skins and handedness are not interpolable: the nearest base corner supplies them.
    vertex.tangent[3] = c.v[dominant]->tangent[3];
    vertex.joints = c.v[dominant]->joints;
    vertex.weights = c.v[dominant]->weights;
    for (std::size_t target = 0; target < base.morphs.size(); ++target) {
      const auto& from = base.morphs[target];
      auto& to = out.morphs[target];
      interpolate(from.position, to.position, i, c, weights);
      interpolate(from.normal, to.normal, i, c, weights);
      interpolate(from.tangent, to.tangent, i, c, weights);
    }
    const glm::vec3 normal = direction(base, plan, source);
    vertex.normal = {normal.x, normal.y, normal.z};
    include_bounds(out.bounds, vertex.position);
    out.bounds.valid = true;

    // Steps one micro-edge along the canonical triangle's edges 0-1 and 0-2: the base surface
    // is linear in barycentrics, so the stepped points' attributes are exact.
    const glm::vec3 p0 = vec3(c.v[0]->position);
    const glm::vec3 edge_a = vec3(c.v[1]->position) - p0;
    const glm::vec3 edge_b = vec3(c.v[2]->position) - p0;
    const float length_a = glm::length(edge_a);
    const float length_b = glm::length(edge_b);
    const float s = std::isfinite(step[i]) ? step[i] : 0.0f;
    const float ka = length_a > 0.0f ? s / length_a : 0.0f;
    const float kb = length_b > 0.0f ? s / length_b : 0.0f;
    auto& steps = result.steps[i];
    steps.position_a = {edge_a.x * ka, edge_a.y * ka, edge_a.z * ka, 0.0f};
    steps.position_b = {edge_b.x * kb, edge_b.y * kb, edge_b.z * kb, 0.0f};
    const glm::vec2 uv0 = vec2(c.v[0]->uv[0]);
    const glm::vec2 uv1 = vec2(c.v[0]->uv[1]);
    const glm::vec2 uv0_a = (vec2(c.v[1]->uv[0]) - uv0) * ka;
    const glm::vec2 uv0_b = (vec2(c.v[2]->uv[0]) - uv0) * kb;
    const glm::vec2 uv1_a = (vec2(c.v[1]->uv[1]) - uv1) * ka;
    const glm::vec2 uv1_b = (vec2(c.v[2]->uv[1]) - uv1) * kb;
    steps.uv0 = {uv0_a.x, uv0_a.y, uv0_b.x, uv0_b.y};
    steps.uv1 = {uv1_a.x, uv1_a.y, uv1_b.x, uv1_b.y};
  }
  result.bytes = count * (kDicedBytesPerVertex + base.morphs.size() * kDicedBytesPerMorphVertex) +
                 micro_triangles * kDicedBytesPerTriangle;
  return result;
}

#else

bool dicing_available() noexcept {
  return false;
}

DicedPrimitive dice_primitive(const DicingRequest& request, const DicingCameraView&) {
  DicedPrimitive result;
  result.requested_rate = request.rate;
  result.effective_rate = request.rate;
  result.fits = false;
  return result;
}

#endif

}  // namespace vecto::renderer::gltf
