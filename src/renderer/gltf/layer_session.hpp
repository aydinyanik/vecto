#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include "vecto/core/resource_budget.hpp"
namespace vecto::solid {struct SolidFrameInput;struct CatcherShadowSet;}
namespace vecto::renderer::gltf {
class CanvasBridge;
struct LayerLifetimeStats final {
  std::uint64_t engines{},material_uploads{},target_rebinds{},rendered_frames{};
  // Optional diagnostics: latest completed GPU sample may precede the UI request.
  std::uint64_t gpu_samples{},gpu_ns{},worker_ns{};
};
LayerLifetimeStats layer_lifetime_stats();
// Owns one native-layer Filament engine on its producer thread. The UI consumes
// the existing external Vulkan bridge; interactive frames never read pixels back.
class LayerSession final {
 public:
  LayerSession(unsigned,unsigned,std::shared_ptr<CanvasBridge>,const core::ResourceBudget&);
  ~LayerSession();
  void resize(unsigned,unsigned,std::shared_ptr<CanvasBridge>);
  void request(std::uint64_t);
  bool can_render();
  bool pending() const;
  std::uint64_t completed() const;
  // Receives the frame's catcher shadow sources (null: none) before the frame is
  // submitted, so a consumer can pair them with its image (LayerPreview::catcher_shadows).
  using ShadowSink=std::function<void(const std::shared_ptr<const solid::CatcherShadowSet>&)>;
  bool render(solid::SolidFrameInput,std::uint64_t,const ShadowSink& shadows={});
  // Displacement dicing (LayerScene::dice): `ready` runs on another thread when diced meshes
  // wait for the next render of the same frame.
  void geometry_ready(std::function<void()> ready);
  [[nodiscard]] bool dicing_pending() const;
  [[nodiscard]] std::string dicing_notice() const;
 private:
  struct State;
  std::unique_ptr<State> state_;
};
}
