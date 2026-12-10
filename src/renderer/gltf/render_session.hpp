#pragma once
#include "frame_platform.hpp"
#include "reference_scene.hpp"
#include "render_timing.hpp"
#include "vecto/core/gltf_frame.hpp"
#include "solid/render/solid_frame_input.hpp"
#include <filesystem>
#include <functional>
#include <string>
#include <utility>
namespace filament {class Renderer;class View;class SwapChain;}
namespace vecto::solid {struct CanvasTexture;struct EnvironmentMap;}
namespace vecto::renderer::gltf {
class LayerEnvironment;
// The compiled material packages deployed beside the executable (never the working directory).
std::filesystem::path material_package_folder();
// Conservative lower bound: driver, spatial AA, producer targets and scene baseline.
std::size_t minimum_session_bytes(unsigned width,unsigned height);
// Construct, render and destroy on one worker. UI pumps the bridge independently.
class RenderSession final {
 public:
  RenderSession(const core::GltfFrame&,unsigned,unsigned,std::shared_ptr<CanvasBridge>,const core::ResourceBudget&);
  ~RenderSession();
  // `artwork`: live textures of the frame's `artboard` bindings, keyed by the binding's
  // `artboard` (Material channel captures on the canvas device, procedural-materials.md 10).
  bool render(const core::GltfFrame&,uint64_t,bool capture=false,
      const std::vector<std::shared_ptr<const solid::CanvasTexture>>& fields = {},
      const std::vector<solid::SolidMaterialArtwork>& artwork = {});
  void request(uint64_t epoch) {platform_.request(epoch);}
  bool can_render() {return platform_.can_render();}
  bool pending() const {return platform_.pending();}
  uint64_t completed() const {return platform_.completed();}
  std::shared_ptr<const core::ImagePixels> read_pixels(); // Explicit final-output path only.
  // Displacement dicing (ReferenceScene::dicing): `ready` runs on another thread when diced
  // meshes wait for the next render().
  void geometry_ready(std::function<void()> ready) {reference_->geometry_ready(std::move(ready));}
  [[nodiscard]] bool dicing_pending() const {return reference_->dicing_pending();}
  [[nodiscard]] std::string dicing_notice() const {return reference_->dicing_notice();}
 private:
  unsigned width_,height_;
  core::ResourceBudget::Lease driver_;
  FramePlatform platform_;
  filament::Engine* engine_{};
  filament::Renderer* renderer_{};
  filament::Scene* scene_{};
  filament::View* view_{};
  filament::Camera* camera_{};
  filament::SwapChain* swapchain_{};
  std::unique_ptr<ReferenceScene> reference_;
  std::filesystem::path packages_;
  // Live artwork textures in use, each with a stable identity while it is held.
  std::vector<std::pair<std::shared_ptr<const solid::CanvasTexture>,std::uint64_t>> live_holds_;
  std::uint64_t next_live_identity_{};
  void update_live_artwork(const std::vector<solid::SolidMaterialArtwork>&);
  // Image-based lighting of GltfFrame::environment_preset (3D Preview panel), built on
  // the first frame that asks for it and kept while the preset and rotation stay. Shared
  // so builds without the environment renderer (VECTO_GLTF_ENVIRONMENT) never destroy one.
  std::shared_ptr<LayerEnvironment> environment_;
  std::shared_ptr<const solid::EnvironmentMap> environment_map_;
  std::optional<std::size_t> environment_preset_;
  double environment_rotation_{};
  core::ResourceBudget::Lease environment_charge_;
  const core::ResourceBudget* budget_{};
  void update_environment(const core::GltfFrame&);
  std::shared_ptr<void> assets_;
  uint32_t camera_id_{};
  std::shared_ptr<core::ImagePixels> captured_;
  bool timing_{};
  uint32_t measured_frame_{};
  RenderTiming gpu_,evaluation_;
  void collect_timing();
  void cleanup();
};
}
