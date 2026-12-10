#pragma once
#include "vecto/core/resource_budget.hpp"
#include <filesystem>
#include <memory>
namespace filament {class Engine;class Scene;class Camera;class Renderer;}
namespace vecto::renderer::gltf {
// One shaded participant render plus a cheap atlas copy of its exact hardware
// depth. The existing external bridge transports both without a CPU readback.
class ParticipantCapture final {
 public:
  ParticipantCapture(filament::Engine&,filament::Scene&,filament::Camera&,const core::ResourceBudget&,const std::filesystem::path&);
  ~ParticipantCapture();
  void prepare(unsigned width,unsigned height);
  void render(filament::Renderer&,unsigned row,unsigned rows);
  // Region depth (particles-3d-gltf.md 4.1): set before beginFrame (Filament uploads uniforms
  // there). Enabled, render_depth writes only the nearest surface's linear camera depth bits
  // into the right half of a 2*width atlas; near/far are the camera's in linear depth units.
  // `excluded`: some visible mesh has Receive Shadows off (LayerScene::shadow_exclusions); its
  // pixels carry bit 10 of blue (gaussian-splats.md 7, GS-007).
  void linear_depth(bool enabled,float near=0,float far=0,bool orthographic=false,bool excluded=false);
  void render_depth(filament::Renderer&);
 private:
  struct State;
  std::unique_ptr<State> state_;
};
}
