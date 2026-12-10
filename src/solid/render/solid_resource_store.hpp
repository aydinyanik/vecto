#pragma once
#include "solid_frame_input.hpp"
#include "solid/geometry/solid_geometry.hpp"
#include "solid/geometry/solid_surface.hpp"
#include "render_budget.hpp"
#include <list>
#include <unordered_map>
namespace vecto::solid {
struct SolidSceneStats {
  unsigned mesh_builds{}, basis_builds{};
  double mesh_ms{};
  std::size_t cached_bytes{};
};
// Shared immutable geometry is pinned by every resident backend scene.
class SolidResourceStore final {
 public:
  explicit SolidResourceStore(std::size_t budget,double tolerance);
  struct MeshKey {
    core::ContentFingerprint path;
    core::SolidIntent geometry;
    std::optional<core::Parametric3DIntent> parametric_3d{};
    friend bool operator==(const MeshKey&, const MeshKey&) = default;
  };
  struct MeshKeyHash { std::size_t operator()(const MeshKey&) const noexcept; };
  struct MeshEntry {
    std::shared_ptr<const Mesh> mesh;
    Vec3 low{}, high{};
    std::size_t bytes{};
    bool gltf_pose{};
    std::list<MeshKey>::iterator recent;
    std::shared_ptr<RenderBudget::Reservation> reservation;
  };
  struct BasisEntry {
    std::shared_ptr<const SurfaceBasis> basis;
    std::size_t bytes{};
    std::list<core::ContentFingerprint>::iterator recent;
    std::shared_ptr<RenderBudget::Reservation> reservation;
  };
  const MeshEntry& mesh(const SolidFrameObject&);
  // A constant Displacement (SG-007, SurfaceValues::displacement_offset): `base` with every
  // vertex moved `offset` mesh-local units along its normal, one shared mesh per input. No
  // dicing: a constant moves the whole surface alike.
  [[nodiscard]] std::shared_ptr<const Mesh> offset_mesh(const std::shared_ptr<const Mesh>& base, float offset);
  void evict();
  [[nodiscard]] std::shared_ptr<RenderBudget::Reservation> pin_texture(const CanvasTexture&);
  [[nodiscard]] std::shared_ptr<RenderBudget::Reservation> pin_environment(const EnvironmentMap&);
  std::unordered_map<std::string,std::weak_ptr<const CanvasTexture>> source_textures;
  double tolerance_;
  std::size_t budget_;
  std::unordered_map<MeshKey, MeshEntry, MeshKeyHash> meshes_;
  std::list<MeshKey> recent_meshes_;
  std::unordered_map<core::ContentFingerprint, BasisEntry, core::ContentFingerprintHash> bases_;
  std::list<core::ContentFingerprint> recent_bases_;
  std::size_t bytes_{};
  std::shared_ptr<const Mesh> plane_mesh_; // Every artwork plane's quad.
  SolidSceneStats stats_;
  std::shared_ptr<RenderBudget> ledger{std::make_shared<RenderBudget>()};
 private:
  struct OffsetMesh {
    // Weak: a cache entry never keeps a replaced mesh alive.
    std::weak_ptr<const Mesh> base;
    float offset{};
    std::weak_ptr<const Mesh> mesh;  // pinned by the scenes that show it
    std::shared_ptr<RenderBudget::Reservation> reservation;
  };
  std::vector<OffsetMesh> offset_;
  std::unordered_map<const void*,std::weak_ptr<RenderBudget::Reservation>> images_;
  std::shared_ptr<RenderBudget::Reservation> pin_image(const void*,std::size_t);
  std::shared_ptr<RenderBudget::Reservation> reserve_cache(std::size_t);
  void evict_to(std::size_t);
};
}
