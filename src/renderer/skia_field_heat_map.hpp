#pragma once
#include "vecto/core/document_primitives.hpp"
#include <cstdint>
#include <memory>

class SkCanvas;
namespace vecto::core { struct FieldHeatMap; struct CanvasProjection; }
namespace vecto::renderer {
// Retains an immutable raster or a per-pixel GPU Field program across repaints.
class FieldHeatMapOverlay final {
 public:
  explicit FieldHeatMapOverlay(const core::FieldHeatMap&);
  // Returns true while a Growth Field's map is still solving and needs another frame.
  bool draw(SkCanvas&, const core::CanvasProjection&, std::uint32_t color = 0xFFFF2020u) const;
  [[nodiscard]] core::Rect world_bounds() const noexcept;
 private:
  struct Data;
  std::shared_ptr<const Data> data_;
};
}  // namespace vecto::renderer
