#pragma once
#include "vecto/core/node_graph.hpp"

namespace vecto::core {
// Clip Timing (graph query): editorial timing of a video clip at the current
// frame. With no explicit target it uses the topmost video clip active on the
// graph owner's artboard. Record timecode works without any clip.
[[nodiscard]] std::vector<GraphWriteProperty> graph_clip_timing_outputs();
[[nodiscard]] std::optional<GraphValue> graph_clip_timing(const Document&, const Uuid& owner,
    const std::optional<Uuid>& target, double frame, std::string_view socket, std::string& error);
// Non-drop-frame HH:MM:SS:FF at a rounded integer frame rate.
[[nodiscard]] std::string graph_timecode(double seconds, double fps);
} // namespace vecto::core
