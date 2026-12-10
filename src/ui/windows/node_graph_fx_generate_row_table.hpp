#pragma once
#include "node_graph_fx_row_table.hpp"

#include <span>

namespace vecto::ui::windows {

// The FX row schema of the generative, simulation and cleanup FX kinds (Contour Lines,
// SDF Blend, Seamless Blend, Speed Lines, Reaction Diffusion, Rain Drops, Lenia, Remove
// Small Details, Edge Smoothing), in card order per kind, mirroring each FX's inspector.
[[nodiscard]] std::span<const NodeGraphFxSetting> node_graph_fx_generate_settings();

}  // namespace vecto::ui::windows
