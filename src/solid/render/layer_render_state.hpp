#pragma once
#include "interaction_quality.hpp"
#include "render_identity.hpp"
#include <string>
#include <unordered_map>
namespace vecto::solid {
struct LayerRenderState final {
  DenoiseCadence cadence;
  std::string filter_error;
  bool refined{},partial_sample{};
  unsigned samples{};
};
class LayerRenderStates final {
 public:
  LayerRenderState& film(const RenderFilmKey&);
  void retire(const RenderSceneKey&);
  void release(const RenderFilmKey&);
 private:
  std::unordered_map<RenderFilmKey,LayerRenderState,RenderFilmKeyHash> films_;
};
}
