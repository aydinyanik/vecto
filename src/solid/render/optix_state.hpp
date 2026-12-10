#pragma once
#include "render.hpp"
#include "gpu_film_state.hpp"
#include "cuda_wavefront.hpp"
#include "cuda_artwork.hpp"
#include "gpu_scene_state.hpp"
#include <unordered_map>

namespace vecto::solid {
void optix_check(OptixResult);
struct GpuRenderer::Impl final : GpuFilmState, GpuSceneState {
  CUcontext context{};
  CUstream stream{};
  CUevent start{}, finished{};
  OptixDeviceContext optix{};
  OptixModule module{};
  OptixPipeline pipeline{};
  OptixDenoiser denoiser{};
  // The worker filters one film at a time. Vendor workspace is shared, never
  // parked with each layer's accumulation, and set up for the selected film's
  // capacity: OptiX invokes any smaller extent, so resolution switches during
  // interaction neither allocate nor re-run setup.
  Buffer denoiser_state, denoiser_scratch, average_color;
  unsigned denoiser_width{}, denoiser_height{};
  OptixProgramGroup raygen{}, miss{}, shadow_miss{}, hit{};
  // Two published display snapshots. published[n] orders a present after its
  // copy; presented[n] keeps the worker from overwriting a slot still being read.
  CUstream presentation_stream{};
  std::array<Buffer,2> staging;
  std::array<CUevent,2> published{},presented{};
  std::array<std::pair<unsigned,unsigned>,2> staged_size{};
  unsigned latest_slot{~0u};
  std::string name;
  std::array<OptixShaderBindingTable,2> sbt{};
  Buffer parameters, records;
  // Keyed by the shared mesh: instances (clones) of one mesh share its acceleration.
  std::unordered_map<const Mesh*,std::unique_ptr<DeviceMesh>> meshes;
  std::unordered_map<const EnvironmentMap*,std::shared_ptr<DeviceEnvironment>> environment_pool;
  std::vector<std::unique_ptr<DeviceTexture>> textures;
  unsigned uploaded_textures{};
  unsigned rebuilt_meshes{};
  float elapsed{};
  std::array<unsigned char,16> uuid{};
  std::unique_ptr<CudaWavefront> shading;
  std::unordered_map<RenderSceneKey, GpuSceneState, RenderSceneKeyHash> scenes;
  std::unordered_map<RenderFilmKey, GpuFilmState, RenderFilmKeyHash> films;
  std::optional<RenderSceneKey> selected_scene;
  std::optional<RenderFilmKey> selected_film;
  std::shared_ptr<RenderBudget> budget{std::make_shared<RenderBudget>()};
  void park_film();
  void reserve_denoiser();
  // Displacement (gpu_displacement.cpp, SG-007): match the scene's diced meshes and rerun the
  // displacement of value edits; dice against a film camera; upload the mesh views and instances
  // (diced meshes in place of their base meshes) and rebuild the instance structure on change.
  bool update_displacement(const Scene&); // true when a diced structure was refitted
  bool dice(const RayCamera&, bool wait);
  void bind_instances(const Scene&, bool force);
  void current() const;
  void launch(KernelPass);
  OptixImage2D image(CUdeviceptr, unsigned stride, OptixPixelFormat) const;
  ~Impl();
};
}  // namespace vecto::solid
