#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>
namespace vecto::core {struct GltfPrimitive;}
namespace vecto::solid {struct Scene;struct RayCamera;}
namespace vecto::renderer::gltf {
// Renderer-owned BSP of artwork and admitted sampled GLTF alpha triangles.
// Original-instance buffers retain local attributes; navigation changes draw order.
class CardPartition final {
 public:
  static constexpr std::size_t budget_bytes=64ULL<<20;
  struct Fragment final {
    std::size_t group{};
    std::uint32_t offset{},count{};
    std::array<float,3> minimum{},maximum{};
  };
  struct Group final {
    std::size_t instance{};
    std::shared_ptr<const core::GltfPrimitive> primitive;
    std::vector<std::size_t> fragments;
  };
  CardPartition();
  ~CardPartition();
  // Bounds-only camera admission; admitted meshes remain selected for this scene.
  bool update(const solid::Scene&,const solid::RayCamera&);
  bool active() const;
  const std::vector<Fragment>& fragments() const;
  const std::vector<Group>& groups() const;
  std::vector<std::uint16_t> blend_order(const solid::RayCamera&) const;
 private:
  struct State;
  std::unique_ptr<State> state_;
};
}
