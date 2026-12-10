// The Embree tracer's diced meshes (shader-graph.md SG-007 "Dicing"; cpu_displacement.hpp).
// When dicing runs is the same as for the NVIDIA tracer (gpu_displacement.cpp): value edits in
// update_cpu_displacement (redisplace + refit), new views in dice_cpu_displacement (planned on
// another thread while the current dicing stays traced; the first dicing and final output wait).
#include "cpu_displacement.hpp"

#include "cpu_scene_state.hpp"
#include "micro_displacement_job.hpp"

#include <algorithm>
#include <stdexcept>

namespace vecto::solid {
namespace {

constexpr double kSettleSeconds = 0.3;

MicroDisplacement displacement_job(const CpuSceneState& state, const Scene& scene, const CpuDicedMesh& diced) {
  MicroDisplacement job{};
  job.scene.materials = scene.materials.data();
  job.scene.textures = state.textures.data();
  job.scene.shader_words = scene.shader_words.data();
  job.scene.shader_pool = scene.shader_pool.data();
  job.scene.shader_maps = scene.shader_maps.data();
  job.instance = scene.instances[diced.group.instances.front()];
  job.material = diced.group.material;
  job.base = diced.view.base;
  job.pattern = diced.view.pattern;
  job.triangle_steps = diced.steps.data();
  job.scale = diced.group.scale;
  job.midlevel = diced.group.midlevel;
  job.vertex_count = std::uint32_t(diced.plan.micro_vertex_count);
  job.triangle_count = std::uint32_t(diced.plan.micro_triangle_count);
  job.positions = diced.positions;
  job.normals = const_cast<Vec3*>(diced.normals.data());
  job.triangles = nullptr;
  job.triangle_patch = nullptr;
  return job;
}

MeshView base_view(const Mesh& mesh) {
  return {mesh.vertices.data(), mesh.triangles.data(), mesh.normals.empty() ? nullptr : mesh.normals.data(),
          mesh.normal_triangles.empty() ? nullptr : mesh.normal_triangles.data(),
          mesh.surface.empty() ? nullptr : mesh.surface.data()};
}

void displace(const CpuSceneState& state, const Scene& scene, CpuDicedMesh& diced) {
  displace_micro_vertices(displacement_job(state, scene, diced));
}

// Commits the micro-mesh after its vertices moved: refit quality while values are edited, a
// full build once they pause.
void commit_positions(CpuDicedMesh& diced, RTCBuildQuality quality) {
  auto& api = embree_runtime();
  api.rtcSetGeometryBuildQuality(diced.geometry, quality);
  api.rtcUpdateGeometryBuffer(diced.geometry, RTC_BUFFER_TYPE_VERTEX, 0);
  api.rtcCommitGeometry(diced.geometry);
  api.rtcCommitScene(diced.traced->scene);
}

void apply_plan(CpuSceneState& state, RTCDevice device, const std::shared_ptr<RenderBudget>& budget,
                CpuDicedMesh& diced, DicingPlan plan, DicingTarget target) {
  if (plan.micro_vertex_count > 0xffffffffull || plan.micro_triangle_count > 0xffffffffull) {
    throw RenderBudgetExceeded();
  }
  auto& api = embree_runtime();
  const auto vertices = std::size_t(plan.micro_vertex_count);
  const auto triangles = std::size_t(plan.micro_triangle_count);
  diced.reservation.reset();
  diced.reservation = budget->reserve(RenderAllocation::shared, plan.estimated_bytes);
  diced.plan = std::move(plan);
  diced.steps = dicing_triangle_steps(diced.plan, diced.mesh->triangles.size());
  const auto expanded = expand_dicing(diced.plan);
  diced.triangles.resize(triangles);
  for (std::size_t index = 0; index < triangles; ++index) {
    diced.triangles[index] = {expanded.indices[3 * index], expanded.indices[3 * index + 1], expanded.indices[3 * index + 2]};
  }
  diced.triangle_patch = expanded.triangle_patch;
  diced.normals.assign(vertices, Vec3{0, 0, 1});
  auto mesh = std::make_shared<CpuMesh>();
  mesh->source = diced.mesh;
  mesh->scene = api.rtcNewScene(device);
  api.rtcSetSceneFlags(mesh->scene, RTC_SCENE_FLAG_FILTER_FUNCTION_IN_ARGUMENTS);
  const auto geometry = api.rtcNewGeometry(device, RTC_GEOMETRY_TYPE_TRIANGLE);
  api.rtcSetGeometryMask(geometry, kVisibilityBoth | kVisibilityBaseline);
  // Embree may load 16 bytes for the final float3: its own buffer supplies the padding.
  auto* positions = static_cast<Vec3*>(api.rtcSetNewGeometryBuffer(geometry, RTC_BUFFER_TYPE_VERTEX, 0,
                                                                   RTC_FORMAT_FLOAT3, sizeof(Vec3), std::max<std::size_t>(1u, vertices)));
  if (!positions) {
    api.rtcReleaseGeometry(geometry);
    throw std::runtime_error("Cannot allocate Embree vertex buffer for a diced mesh");
  }
  api.rtcSetSharedGeometryBuffer(geometry, RTC_BUFFER_TYPE_INDEX, 0, RTC_FORMAT_UINT3, diced.triangles.data(), 0,
                                 sizeof(Triangle), triangles);
  diced.positions = positions;
  diced.geometry = geometry;
  diced.traced = mesh;
  diced.view.base = base_view(*diced.mesh);
  diced.view.pattern = diced.plan.view();
  diced.view.triangle_patch = diced.triangle_patch.data();
  displace(state, state.source, diced);
  api.rtcCommitGeometry(geometry);
  api.rtcAttachGeometry(mesh->scene, geometry);
  api.rtcReleaseGeometry(geometry);
  api.rtcCommitScene(mesh->scene);
  diced.diced = true;
  diced.values_changed = false;
  diced.refitted = false;
  diced.target = std::move(target);
}

std::uint64_t dicing_budget(const CpuSceneState& state, const std::shared_ptr<RenderBudget>& budget) {
  const auto quarter = budget->total() / 4u;
  const auto available = std::min<std::size_t>(quarter, budget->available(RenderAllocation::shared));
  return std::max<std::uint64_t>(1u, available / std::max<std::size_t>(1u, state.displacement.meshes.size()));
}

} // namespace

bool update_cpu_displacement(CpuSceneState& state, const Scene& scene) {
  auto groups = displaced_groups(scene);
  std::vector<std::unique_ptr<CpuDicedMesh>> next;
  next.reserve(groups.size());
  auto& current = state.displacement.meshes;
  for (auto& group : groups) {
    const auto& mesh = scene.meshes[group.mesh];
    auto found = std::ranges::find_if(current, [&](const auto& entry) {
      return entry && entry->mesh == mesh && entry->group.material == group.material;
    });
    if (found == current.end()) {
      found = std::ranges::find_if(current, [&](const auto& entry) { return entry && entry->mesh == mesh; });
    }
    std::unique_ptr<CpuDicedMesh> entry;
    if (found != current.end()) {
      entry = std::move(*found);
    } else {
      entry = std::make_unique<CpuDicedMesh>();
      entry->mesh = mesh;
    }
    auto values = displacement_values(scene, group);
    entry->group = std::move(group);
    if (!(entry->values == values)) {
      entry->values = std::move(values);
      entry->values_changed = true;
    }
    next.push_back(std::move(entry));
  }
  current = std::move(next);
  bool refitted = false;
  for (auto& diced : current) {
    if (!diced->diced || !diced->values_changed) continue;
    displace(state, scene, *diced);
    commit_positions(*diced, RTC_BUILD_QUALITY_REFIT);
    diced->values_changed = false;
    diced->refitted = true;
    diced->last_refit = std::chrono::steady_clock::now();
    refitted = true;
  }
  return refitted;
}

bool dice_cpu_displacement(CpuSceneState& state, RTCDevice device, const std::shared_ptr<RenderBudget>& budget,
                           const RayCamera& camera, unsigned width, unsigned height, bool wait) {
  if (state.displacement.meshes.empty() || !width || !height) return false;
  const auto dicing = dicing_camera(camera, width, height);
  const auto budget_bytes = dicing_budget(state, budget);
  bool swapped = false;
  bool rebuilt = false;
  for (auto& diced : state.displacement.meshes) {
    const auto target = dicing_target(state.source, diced->group, dicing);
    if (diced->pending.valid() && (wait || dicing_ready(diced->pending))) {
      auto plan = diced->pending.get();
      if (diced->pending_target == target || !diced->diced) {
        apply_plan(state, device, budget, *diced, std::move(plan), diced->pending_target);
        swapped = true;
      }
    }
    if (diced->diced && diced->target == target) {
      if (diced->refitted &&
          std::chrono::duration<double>(std::chrono::steady_clock::now() - diced->last_refit).count() > kSettleSeconds) {
        commit_positions(*diced, RTC_BUILD_QUALITY_MEDIUM);
        diced->refitted = false;
        rebuilt = true;
      }
      continue;
    }
    if (diced->pending.valid()) continue; // Still planning: the current dicing stays traced.
    auto job = dicing_job(*diced->mesh, target, budget_bytes);
    if (!diced->diced || wait) {
      apply_plan(state, device, budget, *diced, run_dicing_job(job), target);
      swapped = true;
    } else {
      diced->pending_target = target;
      diced->pending = start_dicing(std::move(job));
    }
  }
  if (swapped || rebuilt) bind_cpu_instances(state, device, true);
  return swapped;
}

void bind_cpu_instances(CpuSceneState& state, RTCDevice device, bool force) {
  auto& api = embree_runtime();
  auto traced = state.source.instances;
  auto meshes = state.meshes;
  std::vector<MeshView> views;
  views.reserve(meshes.size() + state.displacement.meshes.size());
  for (const auto& mesh : state.meshes) {
    views.push_back(with_hidden_edges(with_bevel(base_view(*mesh->source), mesh->bevel.get()), mesh->hidden_edges));
  }
  for (const auto& diced : state.displacement.meshes) {
    if (!diced->diced) continue;
    // Wireframe reads the base triangle's edges (surface_hit): the base mesh's hidden edges.
    diced->view.base.hidden_edges = nullptr;
    for (const auto& mesh : state.meshes) {
      if (mesh->source == diced->mesh && !mesh->hidden_edges.empty()) diced->view.base.hidden_edges = mesh->hidden_edges.data();
    }
    const auto index = std::uint32_t(views.size());
    MeshView view{diced->positions, diced->triangles.data(), diced->normals.data()};
    view.diced = &diced->view;
    views.push_back(view);
    meshes.push_back(diced->traced);
    for (const auto instance : diced->group.instances) traced[instance].mesh = index;
  }
  // A material edit can change an instance's traversal mask (emitters join baselines).
  std::vector<std::uint8_t> masks(traced.size());
  for (std::size_t n = 0; n < traced.size(); ++n) {
    masks[n] = traversal_mask(traced[n], state.source.materials[traced[n].material]);
  }
  state.mesh_views = std::move(views);
  if (force || !state.scene || traced != state.traced_instances || masks != state.traced_masks ||
      meshes != state.traced_meshes) {
    if (state.scene) api.rtcReleaseScene(state.scene);
    state.scene = api.rtcNewScene(device);
    api.rtcSetSceneFlags(state.scene, RTC_SCENE_FLAG_FILTER_FUNCTION_IN_ARGUMENTS);
    state.attach_instances(device, traced, masks, meshes);
    api.rtcCommitScene(state.scene);
  }
  state.traced_instances = std::move(traced);
  state.traced_masks = std::move(masks);
  state.traced_meshes = std::move(meshes);
}

std::string cpu_displacement_note(const CpuSceneState& state) {
  float rate = 0;
  for (const auto& diced : state.displacement.meshes) {
    if (diced->diced && diced->plan.limited_by_memory) rate = std::max(rate, diced->plan.effective_rate);
  }
  return rate > 0 ? displacement_memory_note(rate) : std::string{};
}

} // namespace vecto::solid
