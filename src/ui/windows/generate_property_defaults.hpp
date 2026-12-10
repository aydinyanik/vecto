#pragma once

#include "vecto/core/editor_types.hpp"
#include "vecto/core/document_intents.hpp"
#include <QString>

#include <optional>
#include <string>
#include <string_view>

namespace vecto::ui::windows {
QString maze_tooltip(std::string_view id);
QString repeat_tooltip(std::string_view id);

// The authored default of a Generate or fluid property, read through its
// descriptor from a default generator (of `kind` when given). Fluid properties
// use the Granular material's defaults when `granular` is set.
std::optional<core::PropertyValue> generate_default_value(
    std::string_view id, std::optional<core::GenerateModifierKind> kind = std::nullopt, bool granular = false);

}  // namespace vecto::ui::windows
