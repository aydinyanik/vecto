#pragma once
#include "vecto/core/document_primitives.hpp"
#include <array>
#include <stop_token>
#include <vector>

namespace vecto::core { struct CanonicalPath; }
namespace vecto::geometry {
inline constexpr std::size_t kSoftBodyNodeLimit=768;
inline constexpr std::size_t kSoftBodyTriangleLimit=1536;
// Disposable, indexed rest topology. Coordinates remain artboard document units.
struct SoftBodyMesh final {
  struct Binding final {
    std::array<std::size_t,3> nodes{};
    std::array<double,3> weights{};
    friend bool operator==(const Binding&,const Binding&)=default;
  };
  struct SkinContour final {
    std::vector<Binding> points;
    bool closed{};
    friend bool operator==(const SkinContour&,const SkinContour&)=default;
  };
  std::vector<core::Point> vertices;
  std::vector<std::array<std::size_t,3>> triangles;
  std::vector<std::array<std::size_t,2>> edges;
  std::vector<std::size_t> boundary;
  std::vector<std::size_t> boundary_ends;
  std::vector<double> collision_radii;
  std::vector<SkinContour> skin;
  bool even_odd{};
  double collision_radius{};
  friend bool operator==(const SoftBodyMesh&,const SoftBodyMesh&)=default;
};
// Reuses the collider's error-bounded curve flattening, preserving every contour.
[[nodiscard]] std::vector<std::vector<core::Point>> flatten_collision_boundaries(
    const core::CanonicalPath&,double tolerance,std::stop_token={});
[[nodiscard]] core::CanonicalPath flatten_soft_body_path(
    const core::CanonicalPath&,double tolerance,std::stop_token={});
void bind_soft_body_path(SoftBodyMesh&,const core::CanonicalPath&,double tolerance,std::stop_token={});
// Throws a bounded diagnostic for unsupported topology/size; never truncates a mesh.
[[nodiscard]] SoftBodyMesh build_soft_body_mesh(
    const core::CanonicalPath&,double tolerance,double resolution,std::stop_token={});
}
