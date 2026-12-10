#pragma once
#include "vecto/core/document_value_types.hpp"

#include <string>
#include <unordered_map>

namespace vecto::core {
// Replaces the UUID components of a canonical animation address through `ids` (old id text to
// new id), as hierarchy copies do for tracks. Names and other authored text are left alone.
[[nodiscard]] std::string remap_property_address(std::string property, const std::unordered_map<std::string, Uuid>& ids);
}  // namespace vecto::core
