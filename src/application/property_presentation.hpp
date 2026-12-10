#pragma once

#include "vecto/core/property_definitions.hpp"

#include <vector>

namespace vecto::core {

// Inspector presentation passes over the property catalog, one per converted tab.
void present_properties(std::vector<PropertyDefinition>& definitions);
void present_cloner_properties(std::vector<PropertyDefinition>& definitions);
void present_generate_properties(std::vector<PropertyDefinition>& definitions);
void present_effector_field_properties(std::vector<PropertyDefinition>& definitions);
void present_panel_properties(std::vector<PropertyDefinition>& definitions);

}  // namespace vecto::core
