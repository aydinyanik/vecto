#pragma once
#include "vecto/core/document_value_types.hpp"
#include <optional>

namespace vecto::core {
struct AppearanceEntry;
struct EvaluatedAppearanceEntry;
struct DrawItem;
struct LinearRgba;
[[nodiscard]] EvaluatedAppearanceEntry evaluate_appearance_entry(
    const AppearanceEntry& entry, std::optional<Uuid> tag = {}, const Uuid& definition = {});
// True when sample_appearance_entry_color reads the entry's paint itself: not layered onto
// mesh-mapped, SDF, curvature, thickness, blended or unknown paint.
[[nodiscard]] bool appearance_entry_paint_sampled(const EvaluatedAppearanceEntry& entry) noexcept;
// The linear paint colour of `item`'s evaluated fill or stroke `entry` at the document point
// `world`, `along` (0..1) its path for along-curve gradients, before the entry's opacity.
// Paints appearance_entry_paint_sampled refuses give an approximation (their base colour or
// the ramp at its mapped coordinate).
[[nodiscard]] LinearRgba sample_appearance_entry_color(const EvaluatedAppearanceEntry& entry,
    const DrawItem& item, Point world, double along);
} // namespace vecto::core
