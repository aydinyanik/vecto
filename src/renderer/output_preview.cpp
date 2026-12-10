#include "output_preview.hpp"
#include "skia_output.hpp"
#include "skia_appearance_probe.hpp"
#include "vecto/application/output_encoding.hpp"
#include "vecto/application/output_memory.hpp"
#include "../application/preview_worker.hpp"
#include <stdexcept>

namespace vecto::renderer {
OutputPreview render_output_preview(application::OutputSnapshot& capture, std::stop_token stop) {
  OutputPreview result;
  const auto* budget = capture.memory ? &capture.memory->budget() : nullptr;
  core::Color background;
  auto pixels = [&] {
    auto scene = application::evaluate_output(capture, stop, make_appearance_renderer({}, budget), &result.sampled);
    if (scene.layers_3d) throw std::runtime_error("Automation previews currently require a 2D output capture");
    background = scene.artboards.front().color;
    OutputRenderer renderer(budget);
    return renderer.render(scene, capture.size.width, capture.size.height, capture.size.scale, stop,
        {scene.artboard_bounds.x, scene.artboard_bounds.y});
  }(); // Retire the scene and GPU context/caches before encoding and verification.
  if (capture.memory) capture.memory->scene(0);
  auto encoded = application::encode_output(pixels.width, pixels.height, std::move(pixels.rgba), capture.preset,
      background, stop, application::output_color_profile(capture), budget);
  if (encoded.bytes.size() > application::kPreviewPngLimit) throw core::ResourceLimit("preview PNG above 32 MiB");
  result.memory = std::move(encoded.memory);
  result.png = std::move(encoded.bytes);
  return result;
}
}
