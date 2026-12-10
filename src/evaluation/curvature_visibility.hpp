#pragma once
#include "curvature_region.hpp"
#include <optional>

namespace vecto::core::curvature {

// Preorder, stackless BVH. A rejected node jumps to escape; an accepted branch
// advances to its first child. Leaves contain one edge. Identical CPU/GPU layout.
struct VisibilityNode final {
  Rect bounds;
  std::uint32_t escape{}, edge{};
  bool leaf{}, source{};
};
struct VisibilityEdge final {
  VisibilitySegment boundary;
  bool source{};
};
struct VisibilityHit final {
  double distance{};
  Point normal;
  bool inside{};
};
class Visibility final {
 public:
  ContentFingerprint key;
  std::vector<VisibilityNode> nodes;
  std::vector<VisibilityEdge> edges;
  [[nodiscard]] static std::shared_ptr<const Visibility> build(
      const std::vector<VisibilitySegment>& source, const std::vector<VisibilitySegment>& other, ContentFingerprint key);
  [[nodiscard]] std::optional<VisibilityHit> nearest(Point point, double limit) const noexcept;
  // Entry crossings occlude regular normals; exit crossings occlude inverted normals.
  // The originating surface segment never occludes its own ray.
  [[nodiscard]] double ray(Point point, Point direction, double bias, double distance,
                           bool inverted, bool self, bool other, std::size_t source) const noexcept;
  [[nodiscard]] std::size_t bytes() const noexcept;
};

inline constexpr int kPreviewRays = 64;
inline constexpr int kFinalRays = 64;
// Cosine-weighted angular samples in a cone with half-angle Spread * pi/2.
[[nodiscard]] Point ray_direction(int index, int count, double spread) noexcept;

}  // namespace vecto::core::curvature
