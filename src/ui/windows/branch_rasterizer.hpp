#pragma once
#include "vecto/core/paint_layer_commands.hpp"

namespace vecto::ui::windows {
// Rasterize's renderer: the Final output renderer (renderer::OutputRenderer) created,
// used and destroyed on its own thread, joined before the call returns.
[[nodiscard]] core::BranchRasterizer make_branch_rasterizer();
}  // namespace vecto::ui::windows
