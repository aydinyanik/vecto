#pragma once
#include <filesystem>
#include "vecto/core/tracking_lens.hpp"
#include "vecto/core/resource_budget.hpp"
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
namespace filament {class Engine;class Scene;class MaterialInstance;class Camera;}
namespace vecto::solid {struct Scene;struct PrimaryRegionInput;struct RayCamera;struct PrimaryRasterSample;}
namespace vecto::renderer::gltf {
class FramePlatform;
// Engine-thread adapter for one complete native layer; all instances share depth.
// Shadow catchers are not drawn: the canvas applies their shadows (catcher_shadow_source.hpp).
class LayerScene final {
 public:
  LayerScene(filament::Engine&,filament::Scene&,FramePlatform&,const solid::Scene&,const solid::RayCamera&,const std::filesystem::path&,std::optional<core::TrackingLens> lens={});
  ~LayerScene();
  std::size_t material_instance_count() const;
  std::size_t material_texture_count() const;
  std::size_t retained_texture_bytes(const solid::Scene& next) const;
  const void* mesh_identity(std::uint32_t mesh) const;
  filament::MaterialInstance* participant_material(std::uint32_t participant) const;
  bool prepare_partition(const solid::Scene&,const solid::RayCamera&,std::optional<core::TrackingLens> lens={});
  void select_region(const solid::PrimaryRegionInput*,const solid::RayCamera&);
  // After select_region: a visible mesh of the region has Receive Shadows off (layer 2).
  [[nodiscard]] bool shadow_exclusions() const;
  void select_participant(const solid::PrimaryRasterSample&);
  void update(const solid::Scene&,const std::filesystem::path&,bool materials,bool environment);
  // Displacement (shader-graph.md SG-007): requests diced meshes of the displacing instances
  // of the last update for this camera and film (physical pixels) at the scene's Dicing Rate.
  // A new view is diced off this thread once it settles; `ready` (another thread) then asks
  // for a render. True when a finished dicing was taken: update() again to draw it.
  bool dice(const filament::Camera&,unsigned width,unsigned height,const solid::Scene&,const core::ResourceBudget&);
  void geometry_ready(std::function<void()> ready);
  [[nodiscard]] bool dicing_pending() const;
  [[nodiscard]] std::string dicing_notice() const;
 private:
  struct State;
  std::unique_ptr<State> state_;
};
}
