#pragma once

#include <cstddef>
#include <memory>

namespace filament { class Engine; class Scene; }
namespace vecto::solid { struct Scene; }

namespace vecto::renderer::gltf {
// Engine-thread environment lighting and roughness-filtered reflection maps.
// Reuses bounded GPU targets; environment edits never read pixels back. Turning every
// environment by the same angle only rotates the built light (no rebuild), so dragging
// the rotation stays live.
class LayerEnvironment final {
 public:
  LayerEnvironment(filament::Engine&, filament::Scene&);
  ~LayerEnvironment();
  void update(const solid::Scene&);
  static constexpr std::size_t budget_bytes = 32ULL << 20;
 private:
  struct State;
  std::unique_ptr<State> state_;
};
}
