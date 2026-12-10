#pragma once
#include "vecto/core/property_definitions.hpp"
#include <vector>

namespace vecto::core {
void append_layer_3d_property_definitions(std::vector<PropertyDefinition>&);
// The Export tab's settings (layer_3d_export.*); appended by the function above.
void append_layer_3d_export_definitions(std::vector<PropertyDefinition>&);
}
