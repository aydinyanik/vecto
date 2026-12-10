#include "displacement_groups.hpp"

#include "vecto/core/shader_interpreter.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>
#include <thread>

namespace vecto::solid {

bool material_displaces(const Scene& scene, const Material& material) {
  if (material.program == ~0u || material.displacement_scale == 0.0f) {
    return false;
  }
  if (material.program > scene.shader_words.size() ||
      material.program_words > scene.shader_words.size() - material.program) {
    return false;
  }
  core::shader::ShaderProgramView view;
  view.words = scene.shader_words.data() + material.program;
  view.word_count = material.program_words;
  // Segment record: first instruction, instruction count, registers, inputs mask, outputs.
  const auto instructions = core::shader::shader_segment_word(view, SG_SEGMENT_DISPLACEMENT, 1u);
  const auto output = core::shader::shader_segment_word(view, SG_SEGMENT_DISPLACEMENT, 4u + SG_OUTPUT_DISPLACEMENT);
  return instructions > 0 && output != SG_OUTPUT_NONE;
}

double transform_scale(const Transform& transform) {
  const auto& m = transform.values;
  const double determinant = double(m[0]) * (double(m[5]) * m[10] - double(m[6]) * m[9]) -
                             double(m[1]) * (double(m[4]) * m[10] - double(m[6]) * m[8]) +
                             double(m[2]) * (double(m[4]) * m[9] - double(m[5]) * m[8]);
  const double scale = std::cbrt(std::abs(determinant));
  return std::isfinite(scale) && scale > 1e-12 ? scale : 1.0;
}

std::vector<DisplacedGroup> displaced_groups(const Scene& scene) {
  std::vector<DisplacedGroup> groups;
  for (std::uint32_t index = 0; index < scene.instances.size(); ++index) {
    const auto& instance = scene.instances[index];
    if (instance.mesh >= scene.meshes.size() || instance.material >= scene.materials.size()) {
      continue;
    }
    const auto& material = scene.materials[instance.material];
    const auto& mesh = *scene.meshes[instance.mesh];
    if (mesh.triangles.empty() || !material_displaces(scene, material)) {
      continue;
    }
    auto found = std::ranges::find_if(groups, [&](const DisplacedGroup& group) {
      return group.mesh == instance.mesh && group.material == instance.material;
    });
    if (found == groups.end()) {
      DisplacedGroup group;
      group.mesh = instance.mesh;
      group.material = instance.material;
      // Displacement Scale is in World units: the first instance's scale turns it into the
      // mesh-local offset every instance shares.
      group.scale = float(double(material.displacement_scale) / transform_scale(instance.world_from_local));
      group.midlevel = material.displacement_midlevel;
      groups.push_back(std::move(group));
      found = groups.end() - 1;
    }
    found->instances.push_back(index);
  }
  return groups;
}

DicingCamera dicing_camera(const RayCamera& camera, unsigned width, unsigned height) {
  // Film (u, v) in [0, 1]^2 -> artboard pixels is camera.film; invert it.
  const auto& f = camera.film;
  const double determinant = double(f[0]) * f[4] - double(f[1]) * f[3];
  const double inverse = std::abs(determinant) > 1e-30 ? 1.0 / determinant : 0.0;
  // u = i[0] a + i[1] b + i[2], v = i[3] a + i[4] b + i[5].
  const double i0 = f[4] * inverse, i1 = -f[1] * inverse, i3 = -f[3] * inverse, i4 = f[0] * inverse;
  const double i2 = -(i0 * f[2] + i1 * f[5]), i5 = -(i3 * f[2] + i4 * f[5]);
  // View space -> clip space. Artboard a = fx x / z + cx (perspective) or fx x + cx.
  // Clip x = 2 u w - w and y = 2 v w - w, so that x / w * film_width / 2 is in film pixels.
  glm::dmat4 clip_from_view(0.0);
  const double fx = camera.fx, fy = camera.fy, cx = camera.cx, cy = camera.cy;
  const double ux = 2 * i0 * fx, uy = 2 * i1 * fy, uz = 2 * (i0 * cx + i1 * cy + i2) - 1;
  const double vx = 2 * i3 * fx, vy = 2 * i4 * fy, vz = 2 * (i3 * cx + i4 * cy + i5) - 1;
  // glm is column-major: m[column][row].
  if (camera.orthographic) {
    clip_from_view[0][0] = ux;
    clip_from_view[1][0] = uy;
    clip_from_view[3][0] = uz;
    clip_from_view[0][1] = vx;
    clip_from_view[1][1] = vy;
    clip_from_view[3][1] = vz;
    clip_from_view[3][3] = 1.0;
  } else {
    clip_from_view[0][0] = ux;
    clip_from_view[1][0] = uy;
    clip_from_view[2][0] = uz;
    clip_from_view[0][1] = vx;
    clip_from_view[1][1] = vy;
    clip_from_view[2][1] = vz;
    // Clip z >= 0 in front of the near plane, clip w = view depth.
    const double near = std::max(double(camera.origin_depth), 1e-6);
    clip_from_view[2][2] = 1.0;
    clip_from_view[3][2] = -near;
    clip_from_view[2][3] = 1.0;
  }
  // camera.world_from_view is row-major 3x4; invert its affine part.
  const auto& w = camera.world_from_view;
  glm::dmat4 world_from_view(1.0);
  for (int row = 0; row < 3; ++row) {
    for (int column = 0; column < 4; ++column) {
      world_from_view[column][row] = w[row * 4 + column];
    }
  }
  const glm::dmat4 view_from_world = glm::inverse(world_from_view);
  DicingCamera result;
  result.clip_from_world = glm::mat4(clip_from_view * view_from_world);
  result.film_width = float(std::max(1u, width));
  result.film_height = float(std::max(1u, height));
  result.position = glm::vec3(float(w[3]), float(w[7]), float(w[11]));
  result.orthographic = camera.orthographic != 0;
  return result;
}

DicingTarget dicing_target(const Scene& scene, const DisplacedGroup& group, const DicingCamera& camera) {
  DicingTarget target;
  target.camera = camera;
  target.rate = std::max(scene.dicing_rate, 1e-3f);
  target.transforms.reserve(group.instances.size());
  for (const auto index : group.instances) {
    target.transforms.push_back(scene.instances[index].world_from_local);
  }
  return target;
}

DicingJob dicing_job(const Mesh& mesh, DicingTarget target, std::uint64_t byte_budget) {
  DicingJob job;
  job.positions.reserve(mesh.vertices.size());
  for (const auto& vertex : mesh.vertices) {
    job.positions.emplace_back(vertex.x, vertex.y, vertex.z);
  }
  job.indices.reserve(mesh.triangles.size() * 3u);
  for (const auto& triangle : mesh.triangles) {
    job.indices.push_back(triangle.a);
    job.indices.push_back(triangle.b);
    job.indices.push_back(triangle.c);
  }
  job.target = std::move(target);
  job.byte_budget = byte_budget;
  return job;
}

DicingPlan run_dicing_job(const DicingJob& job) {
  DicingInput input;
  input.positions = job.positions.data();
  input.position_count = std::uint32_t(job.positions.size());
  input.indices = job.indices.data();
  input.index_count = std::uint32_t(job.indices.size());
  input.world_from_local.reserve(job.target.transforms.size());
  for (const auto& transform : job.target.transforms) {
    const auto& m = transform.values;
    glm::mat4 matrix(1.0f);
    for (int row = 0; row < 3; ++row) {
      for (int column = 0; column < 4; ++column) {
        matrix[column][row] = m[row * 4 + column];
      }
    }
    input.world_from_local.push_back(matrix);
  }
  input.camera = job.target.camera;
  input.rate = job.target.rate;
  input.byte_budget = job.byte_budget;
  input.bytes_per_micro_vertex = job.bytes_per_micro_vertex;
  input.bytes_per_micro_triangle = job.bytes_per_micro_triangle;
  return plan_dicing(input);
}

std::future<DicingPlan> start_dicing(DicingJob job) {
  std::promise<DicingPlan> promise;
  auto plan = promise.get_future();
  std::thread([job = std::move(job), promise = std::move(promise)]() mutable {
    try {
      promise.set_value(run_dicing_job(job));
    } catch (...) {
      promise.set_exception(std::current_exception());
    }
  }).detach();
  return plan;
}

bool dicing_ready(const std::future<DicingPlan>& plan) {
  return plan.valid() && plan.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
}

std::vector<float> dicing_triangle_steps(const DicingPlan& plan, std::size_t triangle_count) {
  std::vector<float> steps(triangle_count, 1.0f);
  for (const auto& patch : plan.patches) {
    if (patch.triangle >= triangle_count) {
      continue;
    }
    // The patch's extent in barycentric units of its base triangle.
    float extent = 0.0f;
    for (unsigned a = 0; a < 3; ++a) {
      const glm::vec3 delta = patch.corner_barycentrics[(a + 1) % 3] - patch.corner_barycentrics[a];
      extent = std::max({extent, std::abs(delta.x), std::abs(delta.y), std::abs(delta.z)});
    }
    const float step = extent / float(std::max(1u, patch.level));
    if (step > 0.0f) {
      steps[patch.triangle] = std::min(steps[patch.triangle], step);
    }
  }
  return steps;
}

DisplacementValues displacement_values(const Scene& scene, const DisplacedGroup& group) {
  DisplacementValues values;
  const auto& material = scene.materials[group.material];
  values.material = material;
  const auto words_end = std::min<std::size_t>(scene.shader_words.size(), std::size_t(material.program) +
                                                                                 material.program_words);
  if (material.program < words_end) {
    values.words.assign(scene.shader_words.begin() + material.program, scene.shader_words.begin() + words_end);
  }
  const auto pool_begin = std::min<std::size_t>(scene.shader_pool.size(), std::size_t(material.pool) * 4u);
  const auto pool_end = std::min<std::size_t>(scene.shader_pool.size(), pool_begin + std::size_t(material.pool_rows) * 4u);
  values.pool.assign(scene.shader_pool.begin() + pool_begin, scene.shader_pool.begin() + pool_end);
  for (std::uint32_t slot = 0; slot < material.program_map_count; ++slot) {
    const auto index = std::size_t(material.program_maps) + slot;
    if (index >= scene.shader_maps.size()) {
      break;
    }
    const auto& map = scene.shader_maps[index];
    values.maps.push_back(map);
    values.textures.push_back(map.texture < scene.textures.size() ? scene.textures[map.texture].get() : nullptr);
  }
  values.placement = scene.instances[group.instances.front()].world_from_local;
  values.scale = group.scale;
  values.midlevel = group.midlevel;
  return values;
}

std::string displacement_memory_note(float effective_rate) {
  char text[96];
  std::snprintf(text, sizeof(text), "Displacement detail limited by memory: %.1f px", double(effective_rate));
  return text;
}

} // namespace vecto::solid
