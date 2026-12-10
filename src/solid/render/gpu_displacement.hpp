#pragma once
// The NVIDIA tracer's diced meshes (shader-graph.md SG-007 "Dicing", gpu_displacement.cpp).
// One per (mesh, Material with a `displacement` segment), shared by its instances: the plan's
// records on the device, the displaced micro-mesh, its patch per micro-triangle and its own
// triangle acceleration structure, built with OPTIX_BUILD_FLAG_ALLOW_UPDATE so that value edits
// refit it. A new camera, zoom, film size, Dicing Rate or instance placement is planned on a
// worker thread while the current dicing keeps being traced; the new one replaces it once ready.
#include "cuda_buffer.hpp"
#include "diced_mesh.hpp"
#include "displacement_groups.hpp"
#include "optix_launch.hpp"

#include <chrono>
#include <future>
#include <memory>
#include <vector>

namespace vecto::solid {

struct GpuDicedMesh {
  std::shared_ptr<const Mesh> mesh; // the base mesh; its DeviceMesh holds the base buffers
  DisplacedGroup group;             // this scene's instances, Material, scale and midlevel
  DisplacementValues values;        // what the displaced positions were computed from
  bool values_changed{};            // displace again (and refit) before the next trace

  // The dicing traced now (none until the first plan is applied).
  bool diced{};
  DicingTarget target;
  float effective_rate{1};
  bool limited_by_memory{};
  std::uint32_t vertex_count{}, triangle_count{};
  Buffer corners, sides, edges, patches, steps;
  Buffer positions, normals, triangles, triangle_patch;
  Buffer view;                      // the DicedMeshView MeshView::diced points to
  Buffer acceleration;
  OptixTraversableHandle handle{};
  DicingView pattern{};             // device addresses of the plan's records
  std::shared_ptr<RenderBudget::Reservation> geometry_reservation, acceleration_reservation;

  // Value edits refit; the structure is rebuilt once they pause.
  bool refitted{};
  std::chrono::steady_clock::time_point last_refit{};

  // A dicing being planned on another thread, for `pending_target`.
  std::future<DicingPlan> pending;
  DicingTarget pending_target;
};

struct GpuDisplacement {
  std::vector<std::unique_ptr<GpuDicedMesh>> meshes;
  // Per scene mesh: its device view and acceleration, before diced meshes replace them.
  std::vector<MeshView> base_views;
  std::vector<OptixTraversableHandle> base_handles;
  // The last film camera and size; dicing waits for the first.
  bool has_camera{};
  RayCamera camera{};
  unsigned width{}, height{};
};

} // namespace vecto::solid
