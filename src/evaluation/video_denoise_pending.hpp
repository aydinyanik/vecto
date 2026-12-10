#pragma once
namespace vecto::core {
struct EvaluatedScene;
// Temporal FX still waiting for exact source frames: Video Denoise neighbours and
// Temporal Shift samples captured with provisional decoder frames. Own programs and
// captured input scenes; playback admission also traverses item inputs.
[[nodiscard]] bool pending_temporal_sources(const EvaluatedScene&);
}
