#pragma once
#include "node_graph_fx_row_table.hpp"

#include <span>

namespace vecto::ui::windows {

// The FX row schema of the mapping, surface and lighting FX kinds (Projected Shadow, Spectral
// Refraction, Neighborhood Filter, Coordinate Space, Corner Pin, Normal Map, ST Map, Texture
// Blend, Surface Map, Bevel / Emboss), in card order per kind, mirroring each FX's inspector.
[[nodiscard]] std::span<const NodeGraphFxSetting> node_graph_fx_map_settings();

}  // namespace vecto::ui::windows
