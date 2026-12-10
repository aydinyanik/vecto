#pragma once

#include "vecto/core/document.hpp"

#include <QtCore/QString>
#include <QtCore/QVariant>

#include <vector>

namespace vecto::ui::windows {

// Object Manager presentation of Mask objects aimed at one FX, FX Group, Fill or Stroke:
// they list under that component's row, which shows their chips, instead of under
// their owner. Dormant Masks (a deleted component) stay under their owner.

// Whether `mask` lists under a component row of its parent's Styles.
[[nodiscard]] bool mask_under_component_row(const core::Document& document, const core::Uuid& mask);
// The Masks under `owner` aimed at `component`, in hierarchy (combination) order.
[[nodiscard]] std::vector<core::Uuid> component_masks(const core::Document& document, const core::Uuid& owner,
                                                      const core::Uuid& component);
// One QVariantMap per Mask, in order: id, source, glyph (combine operation), enabled,
// linked, luminance and name; for the delegate's chips.
[[nodiscard]] QVariantList mask_chip_values(const core::Document& document, const core::Uuid& owner,
                                            const core::Uuid& component);
// The pill of a Mask row listed under its owner: "Fill" or "Stroke" for the owner's
// own Fill or Stroke, "Inactive" for a deleted component, else empty.
[[nodiscard]] QString mask_row_target(const core::Document& document, const core::Uuid& mask);
// The tool tip of a component row's chips, naming each Mask and its operation.
[[nodiscard]] QString mask_chip_tooltip(const QVariantList& chips);

}  // namespace vecto::ui::windows
