#pragma once

#include "inspector_refresh.hpp"
#include "inspector_row_factory.hpp"

#include <span>

class QWidget;

namespace vecto::ui::windows {
class CollapsibleAttributeSection;

// The Visibility group of a 3D object (core::RayVisibilityIntent): its switches two to a row,
// folded until opened. `switches` are the object's ray visibility properties in their table's
// order; `receive_shadows` (the object's Receive Shadows, or null) sits beside Casts Shadows.
// The kinds of secondary ray are disabled while Secondary Ray Visible is off, where they have
// no effect.
[[nodiscard]] CollapsibleAttributeSection* make_ray_visibility_section(
    InspectorRowFactory& rows, InspectorRefresh& refresh,
    std::span<const core::PropertyDescriptor* const> switches,
    const core::PropertyDescriptor* receive_shadows, QWidget* parent);

}  // namespace vecto::ui::windows
