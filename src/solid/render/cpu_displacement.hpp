#pragma once
// The Embree tracer's diced meshes (shader-graph.md SG-007 "Dicing"; cpu_displacement.cpp): the
// same plan, pattern and displacement code as the NVIDIA tracer (gpu_displacement.cpp), run on
// the CPU, parallel over micro-vertices. Value edits update the vertex buffer and commit with
// refit quality; the structure is rebuilt with full quality once they pause.
#include "diced_mesh.hpp"
#include "displacement_groups.hpp"
#include "embree_runtime.hpp"
#include "render_budget.hpp"

#include <chrono>
#include <future>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace vecto::solid {

struct CpuMesh;       // cpu_scene_state.hpp
struct CpuSceneState; // cpu_scene_state.hpp

struct CpuDicedMesh {
  std::shared_ptr<const Mesh> mesh; // the base mesh
  DisplacedGroup group;
  DisplacementValues values;
  bool values_changed{};

  // The dicing traced now (none until the first plan is applied).
  bool diced{};
  DicingTarget target;
  DicingPlan plan;                     // the records `view.pattern` points into
  std::vector<float> steps;            // dicing_triangle_steps
  std::vector<Vec3> normals;           // displaced, per micro-vertex
  std::vector<Triangle> triangles;     // shared with Embree
  std::vector<std::uint32_t> triangle_patch;
  Vec3* positions{};                   // Embree's padded vertex buffer
  RTCGeometry geometry{};              // kept alive by `traced`'s scene
  std::shared_ptr<CpuMesh> traced;     // the micro-mesh's Embree scene
  DicedMeshView view{};
  std::shared_ptr<RenderBudget::Reservation> reservation;

  bool refitted{};
  std::chrono::steady_clock::time_point last_refit{};

  std::future<DicingPlan> pending;
  DicingTarget pending_target;
};

struct CpuDisplacement {
  std::vector<std::unique_ptr<CpuDicedMesh>> meshes;
};

// Matches the scene's diced meshes and redisplaces value edits, with `state.textures` already
// bound for `scene`. True when a structure was refitted (the top-level scene then needs a
// rebuild).
bool update_cpu_displacement(CpuSceneState& state, const Scene& scene);

// Dices for a film camera (see GpuRenderer::refresh_displacement). True when a dicing was
// swapped in: the caller binds the instances again and restarts accumulation.
bool dice_cpu_displacement(CpuSceneState& state, RTCDevice device, const std::shared_ptr<RenderBudget>& budget,
                           const RayCamera& camera, unsigned width, unsigned height, bool wait);

// The traced bindings: `traced_instances` with diced meshes in place of their base meshes, the
// mesh views (base meshes, then diced ones) and the top-level scene, rebuilt when they change.
void bind_cpu_instances(CpuSceneState& state, RTCDevice device, bool force);

[[nodiscard]] std::string cpu_displacement_note(const CpuSceneState& state);

} // namespace vecto::solid
