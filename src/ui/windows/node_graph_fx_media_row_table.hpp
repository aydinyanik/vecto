#pragma once
#include "node_graph_fx_row_table.hpp"

#include <span>

namespace vecto::ui::windows {

// The FX row schema of the video, color-management and camera FX kinds (Temporal Shift, the
// OCIO Color Space, Look, Display and CDL kinds, Video Denoise, Display, Compression Cleanup,
// Ink Lines, Deflicker, Depth of Field), in card order per kind, mirroring each FX's inspector.
[[nodiscard]] std::span<const NodeGraphFxSetting> node_graph_fx_media_settings();

}  // namespace vecto::ui::windows
