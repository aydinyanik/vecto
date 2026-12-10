#pragma once
#include "vecto/core/paint_fill.hpp"
namespace vecto::ui::windows {
// What bounds a fill (docs/features/fill.md section 3). Reference Layers falls
// back to the target layer itself when no Fill Reference layer applies.
enum class FillSample : std::uint8_t { references, current, all };
// Fill: click or drag across regions. Lasso: every area mostly inside the loop.
enum class FillMode : std::uint8_t { fill, lasso };
// Areas fill regions; Lines recolor the line under the pointer (on a drawing's
// Lines sublayer); Lines & Areas do both.
enum class FillApply : std::uint8_t { areas, lines, both };
// Session tool preferences, not animated document intent.
struct FillToolOptions final {
  core::PaintFillOptions fill{.gap = 16};
  FillSample sample{FillSample::references};
  FillMode mode{FillMode::fill};
  core::PaintFillTarget target{core::PaintFillTarget::any};
  FillApply apply{FillApply::areas};
  double opacity{1};
  int leftover_area{64};  // Fill Leftovers: largest speck in layer pixels
  friend bool operator==(const FillToolOptions&, const FillToolOptions&) = default;
};
}
