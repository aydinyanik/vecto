#pragma once
#include "node_graph_fx_row_table.hpp"

#include <span>

namespace vecto::ui::windows {

// The FX row schema of the stylize, glitch and time FX kinds (node_graph_fx_settings lists them after
// the first table), in card order per kind, mirroring each FX's inspector.
[[nodiscard]] std::span<const NodeGraphFxSetting> node_graph_fx_stylize_settings();

}  // namespace vecto::ui::windows
