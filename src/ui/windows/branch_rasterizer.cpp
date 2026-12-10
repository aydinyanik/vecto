#include "branch_rasterizer.hpp"
#include "../../renderer/skia_output.hpp"

#include <exception>
#include <thread>

namespace vecto::ui::windows {
core::BranchRasterizer make_branch_rasterizer() {
  return [](const core::EvaluatedScene& scene, core::Point origin, double scale, std::uint32_t width,
            std::uint32_t height, const core::RasterRowConsumer& row) {
    core::ActionResult result{true, {}};
    std::thread worker([&] {
      try {
        renderer::OutputRenderer output;
        (void)output.render_artwork(scene, width, height, origin, scale, true,
            [&](std::uint32_t y, std::span<const std::array<float, 4>> strip) {
              for (std::size_t offset = 0; offset + width <= strip.size(); offset += width)
                row(y + std::uint32_t(offset / width), strip.subspan(offset, width));
            });
      } catch (const std::exception& error) {
        result = {false, error.what()};
      }
    });
    worker.join();
    return result;
  };
}
}  // namespace vecto::ui::windows
