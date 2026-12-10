#pragma once
#include "vecto/core/paint_mix_gpu.hpp"
#include <memory>

namespace vecto::renderer {
// The process's GPU for wet-mixing strokes: a private Ganesh context on another
// queue, created on the first stroke that mixes, used by one stroke worker at a
// time. Strokes fall back to the CPU when it cannot hold 16-bit paint exactly.
[[nodiscard]] std::shared_ptr<core::PaintMixGpu> paint_mix_gpu();
}  // namespace vecto::renderer
