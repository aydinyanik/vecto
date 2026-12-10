#pragma once
#include "vecto/core/property_commands.hpp"

namespace vecto::core {
// Captured once from the displayed document. All samples derive from this layout.
class SelectionResize final {
 public:
  ActionResult capture(const Document&, const EvaluatedScene&, const std::vector<Uuid>&);
  [[nodiscard]] Rect bounds() const noexcept { return bounds_; }
  [[nodiscard]] Point pivot() const noexcept { return pivot_; }
  ActionResult sample(Point factors, Point anchor, bool shape, double degrees, bool rotating,
                      std::vector<TargetPropertyEdits>& output) const;
 private:
  struct Item final {
    Uuid id;
    TransformIntent transform;
    AffineTransform world, parent, parent_inverse;
    Rect local;
    std::optional<PrimitiveIntent> primitive;
    std::optional<Point> text_frame;
    std::optional<PathIntent> path{};
    bool transform_only{};  // Images, video and Paint Layers have no native shape; Shape scales their Transform.
  };
  std::vector<Item> items_;
  Rect bounds_{};
  Point pivot_{};
};
} // namespace vecto::core
