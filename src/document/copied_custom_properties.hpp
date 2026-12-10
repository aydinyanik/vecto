#pragma once
#include "vecto/core/document_value_types.hpp"
#include <functional>
#include <unordered_map>

namespace vecto::core {
struct CustomProperties;
// Custom controls retain their widget identities for multi-editing; structural
// media/preset bindings follow the copied nodes and renewed attachment identities.
void remap_copied_custom_properties(CustomProperties&, const std::function<Uuid(const Uuid&)>&,
                                  const std::unordered_map<std::string, Uuid>&);
}
