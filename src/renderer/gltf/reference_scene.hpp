#pragma once
#include "vecto/core/surface_material.hpp"
#include "vecto/core/gltf_intent.hpp"
#include "materials.hpp"
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
namespace filament { class Engine; class Scene; class Camera; }
namespace vecto::renderer::gltf {
// Disposable engine-thread adapter. Caller owns engine/scene and keeps the returned
// retirement hold until Engine destruction after draining all outstanding work.
class ReferenceScene final {
 public:
  enum class Display { shaded,unlit,wireframe };
  ReferenceScene(filament::Engine&,filament::Scene&,std::shared_ptr<const core::GltfSource>,
                 const core::ResourceBudget&,const std::filesystem::path& materials,unsigned lights=1);
  ~ReferenceScene();
  ReferenceScene(const ReferenceScene&)=delete;
  ReferenceScene& operator=(const ReferenceScene&)=delete;
  void configure(const core::GltfReferenceIntent&);
  void surface_materials(const std::vector<std::vector<core::ResolvedSurfaceMaterial>>&);
  void field_provider(Materials::FieldProvider);
  // Live artwork textures of `artboard` bindings (Materials::LiveArtwork). Call before
  // surface_materials(), which rebinds when their images changed.
  void live_artwork(std::vector<Materials::LiveArtwork>);
  void visibility(const std::vector<bool>&);
   void seek(double seconds,filament::Camera&,double aspect,bool native_camera_assigned=false);
  // Displacement (shader-graph.md SG-007): meshes whose Material displaces are diced for the
  // camera seek() leaves, at kFilamentDicingScale x `rate` film pixels per micro-edge over a
  // `width` x `height` film. Call before seek(). Interactive scenes redice off the engine
  // thread once the view settles and call `ready` (on another thread) when the new meshes can
  // be swapped in by the next seek(); `synchronous` (final output, thumbnails) dices in seek().
  void dicing(float rate,unsigned width,unsigned height,bool synchronous);
  void geometry_ready(std::function<void()> ready);
  // A redice is queued, running or waiting for the next seek().
  [[nodiscard]] bool dicing_pending() const;
  // "Displacement detail limited by memory: 2.6 px" while the budget coarsens the rate.
  [[nodiscard]] std::string dicing_notice() const;
  void display(Display);
  std::shared_ptr<void> retirement_hold() const;
  double evaluation_ms() const;
 private:
  struct State;
  std::unique_ptr<State> state_;
};
}
