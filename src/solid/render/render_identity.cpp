#include "render_identity.hpp"

namespace vecto::solid {
namespace {
std::size_t mix(std::size_t a, std::size_t b) noexcept {
  return a ^ (b + 0x9e3779b9u + (a << 6) + (a >> 2));
}
}
std::size_t LayerRenderKeyHash::operator()(const LayerRenderKey& key) const noexcept {
  return mix(core::Layer3DKeyHash{}(key.layer), key.session);
}
std::size_t RenderSceneKeyHash::operator()(const RenderSceneKey& key) const noexcept {
  return mix(mix(LayerRenderKeyHash{}(key.layer), key.generation), key.retirement);
}
std::size_t RenderFilmKeyHash::operator()(const RenderFilmKey& key) const noexcept {
  return mix(mix(RenderSceneKeyHash{}(key.scene), core::Layer3DRegionKeyHash{}(key.region)), key.epoch);
}
}  // namespace vecto::solid
