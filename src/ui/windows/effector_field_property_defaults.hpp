#pragma once

#include "vecto/core/editor_types.hpp"
#include "vecto/core/effector_field_intent.hpp"

#include <optional>
#include <string_view>

namespace vecto::ui::windows {

// The authored default of an Effector or Field property, read through its
// descriptor from a default owner of the selected kind.
std::optional<core::PropertyValue> effector_field_default_value(
    std::string_view id, std::optional<core::EffectorKind> effector, std::optional<core::FieldKind> field);

}  // namespace vecto::ui::windows
