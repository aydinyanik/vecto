#pragma once
#include <cstddef>
#include <functional>

namespace vecto::core {

// Runs `count` tasks on the Paint Layer stroke lanes, serially below `work`
// units. Strokes and raster brush preparation share these lanes so a stroke
// batch never makes the renderer's per-frame work queue behind it.
void paint_stroke_parallel(std::size_t count, std::size_t work, const std::function<void(std::size_t)>& task);

}  // namespace vecto::core
