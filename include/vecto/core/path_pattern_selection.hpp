#pragma once
#include "vecto/core/editor_types.hpp"
#include <optional>
#include <span>
#include <vector>

namespace vecto::core {
struct PathIntent;
enum class PointPatternMode { repeat, count };
enum class PointPatternCombine { replace, add, subtract, intersect };
struct PointPatternOptions final {
  PointPatternMode mode{PointPatternMode::repeat};
  PointPatternCombine combine{PointPatternCombine::replace};
  int select{1}, skip{1}, count{12}, offset{};
  bool reverse{}, from_active{}, keep_endpoints{}, by_distance{}, restart_contours{true};
};
// Immutable, owner-local anchor/arc-length snapshot. Build once per preview session.
class PathPatternSelection final {
 public:
  explicit PathPatternSelection(const PathIntent& path);
  [[nodiscard]] std::vector<PathComponentRef> select(const PointPatternOptions& options,
      std::span<const PathComponentRef> original, std::optional<Uuid> active = {}) const;
 private:
  struct Contour {
    std::vector<PathComponentRef> anchors;
    std::vector<double> distances;
    double length{};
    bool closed{};
  };
  std::vector<Contour> contours_;
};
} // namespace vecto::core
