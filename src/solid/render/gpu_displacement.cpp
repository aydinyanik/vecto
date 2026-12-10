// The NVIDIA tracer's diced meshes (shader-graph.md SG-007 "Dicing"; gpu_displacement.hpp).
//
// When dicing runs:
// - update_scene -> update_displacement: matches each (mesh, Material) that displaces to its
//   diced mesh. A value edit (program, pool rows, textures, Scale/Midlevel, the placing
//   instance) reruns the displacement kernel on the existing micro-mesh and refits its
//   structure; a new base mesh starts without a dicing.
// - batch at sample 0 and refresh_displacement -> dice: a mesh without a dicing is diced at once
//   for the film camera. A new camera, zoom, film size, Dicing Rate or instance placement
//   is planned on another thread (start_dicing) while the current dicing keeps being traced;
//   refresh_displacement swaps the new one in when its plan is ready and still current, and
//   then tells the caller to restart accumulation. Final output waits for its plan.
// - A refitted structure is rebuilt once value edits pause (kSettleSeconds).
#include "optix_state.hpp"
#include "micro_displacement_job.hpp"

#include <optix_stubs.h>

#include <algorithm>

namespace vecto::solid {
namespace {

constexpr double kSettleSeconds = 0.3;

// What the dicing helpers need from the renderer: its OptiX context, stream, ledger and kernels,
// the device bindings of the scene's Materials, textures and programs, and the host scene.
struct DicingDevice {
  OptixDeviceContext optix{};
  CUstream stream{};
  std::shared_ptr<RenderBudget> budget;
  const CudaWavefront* shading{};
  TransportScene scene{};
  const Scene* source{};
  const std::vector<MeshView>* base_views{};
};

template <typename T>
void upload(Buffer& buffer, const std::vector<T>& values) {
  buffer.allocate(std::max<std::size_t>(1u, values.size()) * sizeof(T), nullptr);
  if (!values.empty()) {
    cuda_check(cuda().cuMemcpyHtoD(buffer.data, values.data(), values.size() * sizeof(T)));
  }
}

// The micro-mesh's triangle structure: built (or rebuilt) with updates allowed, or refitted.
void build_diced_acceleration(const DicingDevice& device, GpuDicedMesh& diced, bool update) {
  const unsigned flags = OPTIX_GEOMETRY_FLAG_NONE;
  OptixBuildInput input{};
  input.type = OPTIX_BUILD_INPUT_TYPE_TRIANGLES;
  auto& triangles = input.triangleArray;
  triangles.vertexBuffers = &diced.positions.data;
  triangles.numVertices = diced.vertex_count;
  triangles.vertexFormat = OPTIX_VERTEX_FORMAT_FLOAT3;
  triangles.vertexStrideInBytes = sizeof(Vec3);
  triangles.indexBuffer = diced.triangles.data;
  triangles.numIndexTriplets = diced.triangle_count;
  triangles.indexFormat = OPTIX_INDICES_FORMAT_UNSIGNED_INT3;
  triangles.indexStrideInBytes = sizeof(Triangle);
  triangles.flags = &flags;
  triangles.numSbtRecords = 1;
  OptixAccelBuildOptions build{};
  build.buildFlags = OPTIX_BUILD_FLAG_ALLOW_UPDATE | OPTIX_BUILD_FLAG_PREFER_FAST_TRACE;
  build.operation = update ? OPTIX_BUILD_OPERATION_UPDATE : OPTIX_BUILD_OPERATION_BUILD;
  OptixAccelBufferSizes sizes{};
  optix_check(optixAccelComputeMemoryUsage(device.optix, &build, &input, 1, &sizes));
  const auto scratch_bytes = std::max<std::size_t>(1u, update ? sizes.tempUpdateSizeInBytes : sizes.tempSizeInBytes);
  auto temporary = device.budget->reserve(RenderAllocation::staging, scratch_bytes);
  if (!update) {
    if (!diced.acceleration_reservation || diced.acceleration_reservation->bytes < sizes.outputSizeInBytes) {
      diced.acceleration_reservation.reset();
      diced.acceleration_reservation = device.budget->reserve(RenderAllocation::shared, sizes.outputSizeInBytes);
    }
    diced.acceleration.allocate(sizes.outputSizeInBytes);
  }
  Buffer scratch;
  scratch.allocate(scratch_bytes);
  optix_check(optixAccelBuild(device.optix, device.stream, &build, &input, 1, scratch.data, scratch.size,
                              diced.acceleration.data, diced.acceleration.size, &diced.handle, nullptr, 0));
  cuda_check(cuda().cuStreamSynchronize(device.stream), "diced mesh acceleration");
}

MicroDisplacement displacement_job(const DicingDevice& device, const GpuDicedMesh& diced) {
  MicroDisplacement job{};
  job.scene = device.scene;
  job.instance = device.source->instances[diced.group.instances.front()];
  job.material = diced.group.material;
  job.base = (*device.base_views)[diced.group.mesh];
  job.pattern = diced.pattern;
  job.triangle_steps = reinterpret_cast<const float*>(diced.steps.data);
  job.scale = diced.group.scale;
  job.midlevel = diced.group.midlevel;
  job.vertex_count = diced.vertex_count;
  job.triangle_count = diced.triangle_count;
  job.positions = reinterpret_cast<Vec3*>(diced.positions.data);
  job.normals = reinterpret_cast<Vec3*>(diced.normals.data);
  job.triangles = reinterpret_cast<Triangle*>(diced.triangles.data);
  job.triangle_patch = reinterpret_cast<std::uint32_t*>(diced.triangle_patch.data);
  return job;
}

// The DicedMeshView hits read: the base mesh's current device view, the plan's records and the
// patch of each micro-triangle.
void upload_view(const DicingDevice& device, GpuDicedMesh& diced) {
  DicedMeshView view{};
  view.base = (*device.base_views)[diced.group.mesh];
  view.pattern = diced.pattern;
  view.triangle_patch = reinterpret_cast<const std::uint32_t*>(diced.triangle_patch.data);
  diced.view.allocate(sizeof(DicedMeshView), &view);
}

// Displaces the existing micro-mesh again (a value edit) and refits its structure.
void redisplace(const DicingDevice& device, GpuDicedMesh& diced) {
  const auto job = displacement_job(device, diced);
  // Materials and programs were copied from pageable memory on the legacy stream, which the
  // render stream does not wait for.
  cuda_check(cuda().cuStreamSynchronize(nullptr), "Material upload before displacement");
  device.shading->displace_vertices(job, device.stream);
  build_diced_acceleration(device, diced, true);
  diced.values_changed = false;
  diced.refitted = true;
  diced.last_refit = std::chrono::steady_clock::now();
}

// Replaces a diced mesh's dicing with `plan`: records, micro-triangles, displaced micro-vertices
// and a new structure. The old buffers are released as they are replaced: no launch is in
// flight between batches.
void apply_plan(const DicingDevice& device, GpuDicedMesh& diced, const DicingPlan& plan, DicingTarget target) {
  const auto& base = *diced.mesh;
  if (plan.micro_vertex_count > 0xffffffffull || plan.micro_triangle_count > 0xffffffffull) {
    throw RenderBudgetExceeded();
  }
  const auto steps = dicing_triangle_steps(plan, base.triangles.size());
  const auto vertices = std::size_t(plan.micro_vertex_count);
  const auto triangles = std::size_t(plan.micro_triangle_count);
  const std::size_t geometry_bytes = plan.corners.size() * sizeof(DicingCorner) +
                                     plan.sides.size() * sizeof(DicingSide) + plan.edges.size() * sizeof(DicingEdge) +
                                     plan.patches.size() * sizeof(DicingPatch) + steps.size() * sizeof(float) +
                                     vertices * 2 * sizeof(Vec3) +
                                     triangles * (sizeof(Triangle) + sizeof(std::uint32_t)) + sizeof(DicedMeshView);
  diced.geometry_reservation.reset();
  diced.geometry_reservation = device.budget->reserve(RenderAllocation::shared, geometry_bytes);
  upload(diced.corners, plan.corners);
  upload(diced.sides, plan.sides);
  upload(diced.edges, plan.edges);
  upload(diced.patches, plan.patches);
  upload(diced.steps, steps);
  diced.positions.allocate(std::max<std::size_t>(1u, vertices) * sizeof(Vec3));
  diced.normals.allocate(std::max<std::size_t>(1u, vertices) * sizeof(Vec3));
  diced.triangles.allocate(std::max<std::size_t>(1u, triangles) * sizeof(Triangle));
  diced.triangle_patch.allocate(std::max<std::size_t>(1u, triangles) * sizeof(std::uint32_t));
  diced.vertex_count = std::uint32_t(vertices);
  diced.triangle_count = std::uint32_t(triangles);
  DicingView pattern = plan.view();
  pattern.corners = reinterpret_cast<const DicingCorner*>(diced.corners.data);
  pattern.sides = reinterpret_cast<const DicingSide*>(diced.sides.data);
  pattern.edges = reinterpret_cast<const DicingEdge*>(diced.edges.data);
  pattern.patches = reinterpret_cast<const DicingPatch*>(diced.patches.data);
  diced.pattern = pattern;
  upload_view(device, diced);
  // The records were copied from pageable memory on the legacy stream.
  cuda_check(cuda().cuStreamSynchronize(nullptr), "dicing records upload");
  const auto job = displacement_job(device, diced);
  device.shading->dice_triangles(job, device.stream);
  device.shading->displace_vertices(job, device.stream);
  build_diced_acceleration(device, diced, false);
  diced.diced = true;
  diced.values_changed = false;
  diced.refitted = false;
  diced.target = std::move(target);
  diced.effective_rate = plan.effective_rate;
  diced.limited_by_memory = plan.limited_by_memory;
}

// Bytes one diced mesh may plan for: a quarter of the ledger (the canvas ledger, or the output
// job's), shared by the scene's diced meshes.
std::uint64_t dicing_budget(const RenderBudget& budget, std::size_t meshes) {
  const auto quarter = budget.total() / 4u;
  const auto available = std::min<std::size_t>(quarter, budget.available(RenderAllocation::shared));
  return std::max<std::uint64_t>(1u, available / std::max<std::size_t>(1u, meshes));
}

} // namespace

bool GpuRenderer::Impl::update_displacement(const Scene& scene) {
  auto groups = displaced_groups(scene);
  std::vector<std::unique_ptr<GpuDicedMesh>> next;
  next.reserve(groups.size());
  for (auto& group : groups) {
    const auto& mesh = scene.meshes[group.mesh];
    // The same mesh with the same Material slot first, then the same mesh with any.
    auto found = std::ranges::find_if(displacement.meshes, [&](const auto& entry) {
      return entry && entry->mesh == mesh && entry->group.material == group.material;
    });
    if (found == displacement.meshes.end()) {
      found = std::ranges::find_if(displacement.meshes, [&](const auto& entry) { return entry && entry->mesh == mesh; });
    }
    std::unique_ptr<GpuDicedMesh> entry;
    if (found != displacement.meshes.end()) {
      entry = std::move(*found);
    } else {
      entry = std::make_unique<GpuDicedMesh>();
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
  displacement.meshes = std::move(next);
  DicingDevice device{optix, stream, budget, shading.get(), {}, &source, &displacement.base_views};
  device.scene.materials = reinterpret_cast<const Material*>(materials.data);
  device.scene.textures = reinterpret_cast<const TextureView*>(texture_views.data);
  device.scene.shader_words = reinterpret_cast<const std::uint32_t*>(shader_words.data);
  device.scene.shader_pool = reinterpret_cast<const float*>(shader_pool.data);
  device.scene.shader_maps = reinterpret_cast<const SurfaceMap*>(shader_maps.data);
  // Value edits: displace the existing micro-mesh again and refit (no redicing).
  bool refitted = false;
  for (auto& diced : displacement.meshes) {
    if (!diced->diced) continue;
    // The base mesh's view may sit at a new scene index.
    upload_view(device, *diced);
    if (!diced->values_changed) continue;
    redisplace(device, *diced);
    refitted = true;
  }
  return refitted;
}

bool GpuRenderer::Impl::dice(const RayCamera& camera, bool wait) {
  if (displacement.meshes.empty()) return false;
  DicingDevice device{optix, stream, budget, shading.get(), {}, &source, &displacement.base_views};
  device.scene.materials = reinterpret_cast<const Material*>(materials.data);
  device.scene.textures = reinterpret_cast<const TextureView*>(texture_views.data);
  device.scene.shader_words = reinterpret_cast<const std::uint32_t*>(shader_words.data);
  device.scene.shader_pool = reinterpret_cast<const float*>(shader_pool.data);
  device.scene.shader_maps = reinterpret_cast<const SurfaceMap*>(shader_maps.data);
  const auto dicing = dicing_camera(camera, capacity_width, capacity_height);
  const auto budget_bytes = dicing_budget(*budget, displacement.meshes.size());
  bool swapped = false;
  bool rebuilt = false;
  for (auto& diced : displacement.meshes) {
    const auto target = dicing_target(source, diced->group, dicing);
    if (diced->pending.valid() && (wait || dicing_ready(diced->pending))) {
      const auto plan = diced->pending.get();
      if (diced->pending_target == target || !diced->diced) {
        apply_plan(device, *diced, plan, diced->pending_target);
        swapped = true;
      }
    }
    if (diced->diced && diced->target == target) {
      const std::chrono::duration<double> since = std::chrono::steady_clock::now() - diced->last_refit;
      if (diced->refitted && since.count() > kSettleSeconds) {
        build_diced_acceleration(device, *diced, false);
        diced->refitted = false;
        rebuilt = true;
      }
      continue;
    }
    if (diced->pending.valid()) continue; // Still planning: the current dicing stays traced.
    auto job = dicing_job(*diced->mesh, target, budget_bytes);
    if (!diced->diced || wait) {
      apply_plan(device, *diced, run_dicing_job(job), target);
      swapped = true;
    } else {
      diced->pending_target = target;
      diced->pending = start_dicing(std::move(job));
    }
  }
  if (swapped || rebuilt) bind_instances(source, true);
  return swapped;
}

bool GpuRenderer::refresh_displacement(const RayCamera& camera, bool wait) {
  auto& i = *impl_;
  i.current();
  return i.dice(camera, wait);
}

DicingState GpuRenderer::dicing_state() const {
  auto state = DicingState::none;
  for (const auto& diced : impl_->displacement.meshes) {
    if (dicing_ready(diced->pending)) return DicingState::ready;
    if (diced->pending.valid()) state = DicingState::planning;
  }
  return state;
}

std::string GpuRenderer::displacement_note() const {
  float rate = 0;
  for (const auto& diced : impl_->displacement.meshes) {
    if (diced->diced && diced->limited_by_memory) rate = std::max(rate, diced->effective_rate);
  }
  return rate > 0 ? displacement_memory_note(rate) : std::string{};
}

} // namespace vecto::solid
