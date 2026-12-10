#pragma once
#include "vecto/core/image_intent.hpp"
#include "vecto/core/gltf_source.hpp"
#include "vecto/core/surface_material.hpp"
namespace vecto::core {
class Document;
struct EvalContext;
class MaterialFieldMapCache;
// Immutable evaluated request. No renderer types or evaluated geometry enter intent.
class GltfFrame final : public ExternalImage {
 public:
  Uuid owner;
  std::shared_ptr<const GltfSource> source;
  GltfReferenceIntent settings;
  std::vector<bool> node_visibility;
  std::vector<std::vector<ResolvedSurfaceMaterial>> surface_materials;
  std::string texture_warning;
  double seconds{};
  std::shared_ptr<const GltfPose> pose; // Shared immutable source pose, including hidden joints.
  unsigned width{},height{};
  bool native_camera{};
  GltfMatrix camera_world{},projection{};
  double near_plane{},far_plane{};
  // Image-based lighting from a bundled environment preset (index into the renderer's
  // preset list), used by the 3D Preview panel; none keeps the settings' direct lights.
  // Rotation is radians about +Y.
  std::optional<std::size_t> environment_preset;
  double environment_rotation{};
  // Displaced meshes are diced until each micro-edge spans about this many screen pixels
  // (shader-graph.md SG-007): the 3D Preview panel's Dicing Rate, or the layer's
  // layer_3d.dicing_rate. Filament dices interactively at 4x this rate.
  double dicing_rate{1};
  std::size_t byte_size() const noexcept override {return std::size_t(width)*height*sizeof(HalfPixel);}
  std::shared_ptr<const ImagePixels> cpu_pixels() const override;
};
// Compare immutable render inputs, retaining source identity across reload/hydration.
// Pose is derived from source, clip and seconds, so allocation identity is irrelevant.
[[nodiscard]] bool same_gltf_frame(const GltfFrame&, const GltfFrame&);
// Thread-safe adapter query: immutable completion metadata only, never GPU work.
using GltfFrameReady=bool(*)(const GltfFrame&);
void set_gltf_frame_ready(GltfFrameReady) noexcept;
[[nodiscard]] bool gltf_frame_ready(const ImagePixels&);
// Derived visibility only: hidden source joints remain in the sampled pose.
[[nodiscard]] bool gltf_frame_paints_meshes(const ImagePixels&);
struct GltfFrameUpdate final {Uuid owner;std::string error;};
using GltfFramePoller=std::vector<GltfFrameUpdate>(*)(std::span<const Uuid>);
void set_gltf_frame_poller(GltfFramePoller) noexcept;
void set_gltf_frames_pending(bool) noexcept;
[[nodiscard]] bool gltf_frames_pending() noexcept;
[[nodiscard]] std::vector<GltfFrameUpdate> poll_gltf_frames(std::span<const Uuid>);
[[nodiscard]] bool gltf_rendering_available() noexcept;
using GltfOfflineRenderer=std::shared_ptr<const ImagePixels>(*)(const GltfFrame&);
// Installed by the renderer adapter; used only by explicit CPU/final consumers.
void set_gltf_offline_renderer(GltfOfflineRenderer) noexcept;
[[nodiscard]] std::shared_ptr<const ImagePixels> gltf_frame_sample(const Document&,const ImageIntent&,double timeline_seconds, const EvalContext* = nullptr, std::shared_ptr<MaterialFieldMapCache>* = nullptr);
}
