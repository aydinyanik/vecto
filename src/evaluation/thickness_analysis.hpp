#pragma once
// Shared preparation of exact local thickness (docs/features/thickness.md): the
// oriented boundary of the closed union of region paths, and its medial axis,
// built on first CPU use. Geometry-keyed and cached; Min/Max only pick the disk
// cap, rounded up so scrubbing them reuses one preparation.
#include "thickness_medial.hpp"
#include "vecto/core/canonical_path.hpp"
#include "vecto/core/content_fingerprint.hpp"
#include <memory>
#include <mutex>
#include <vector>

namespace vecto::core {

class ThicknessAnalysis final {
 public:
  // Null when the regions bound no closed area.
  [[nodiscard]] static std::shared_ptr<const ThicknessAnalysis> analyze(
      const std::vector<std::shared_ptr<const CanonicalPath>>& regions, double radius_limit);

  [[nodiscard]] const std::vector<thickness::Edge>& edges() const noexcept { return edges_; }
  [[nodiscard]] double radius_limit() const noexcept { return radius_limit_; }
  [[nodiscard]] const ContentFingerprint& key() const noexcept { return key_; }
  [[nodiscard]] Rect bounds() const noexcept { return bounds_; }
  // The CPU medial axis (Field samples, export and the no-GPU Fill), built once.
  [[nodiscard]] const thickness::Medial& medial() const;
  // Exact thickness at a point in the regions' space, capped at 2 * radius_limit.
  [[nodiscard]] double thickness(Point point) const;
  [[nodiscard]] std::size_t bytes() const noexcept;

 private:
  std::vector<thickness::Edge> edges_;
  double radius_limit_{};
  ContentFingerprint key_;
  Rect bounds_;
  mutable std::once_flag built_;
  mutable thickness::Medial medial_;
};

// Oriented contours (interior on the left) of the closed union of `regions`.
[[nodiscard]] std::vector<thickness::Edge> thickness_edges(
    const std::vector<std::shared_ptr<const CanonicalPath>>& regions);
// The cached cap for a requested one: the next power of sqrt(2) at or above it.
[[nodiscard]] double thickness_cache_radius(double radius_limit) noexcept;

}  // namespace vecto::core
