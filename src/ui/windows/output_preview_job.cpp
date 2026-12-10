#include "output_preview_job.hpp"

#include "../../renderer/skia_output.hpp"
#include "../../renderer/skia_pixel_preview.hpp"
#include "vecto/core/artboard_render_settings.hpp"

#include <condition_variable>
#include <mutex>
#include <stop_token>
#include <thread>

namespace vecto::ui::windows {

struct OutputPreviewJob::Shared final {
  mutable std::mutex mutex;
  std::condition_variable_any wake;
  std::optional<std::vector<Request>> pending;
  std::stop_source running;  // Stops the set being rendered when a newer one arrives.
  bool working{};
  std::shared_ptr<const std::vector<Frame>> finished;
  std::jthread thread;

  void run(std::stop_token token);
  [[nodiscard]] static Frame render(renderer::OutputRenderer&, Request&, std::stop_token);
};

OutputPreviewJob::Frame OutputPreviewJob::Shared::render(renderer::OutputRenderer& output, Request& request,
                                                         std::stop_token stop) {
  auto& snapshot = request.snapshot;
  Frame frame;
  frame.render_setting = snapshot.render_setting;
  frame.name = snapshot.render_setting_name;
  frame.width = snapshot.size.width;
  frame.height = snapshot.size.height;
  frame.upscale = request.upscale;
  try {
    if (request.render) {
      request.render(output, request, frame, stop);
      return frame;
    }
    const auto* board = snapshot.document.find_artboard(snapshot.artboard);
    if (!board) throw std::runtime_error("The artboard is no longer available");
    const auto bleed = board->settings.bleed;
    auto scene = application::evaluate_output(snapshot, stop);
    const core::Point origin{scene.artboard_bounds.x, scene.artboard_bounds.y};
    const auto& size = snapshot.size;
    auto pixels = std::make_shared<core::PlaybackPixels>(
        output.render_working(scene, size.width, size.height, size.scale, stop, origin));
    // The frame covers the board from its bleed corner, one artboard unit per `scale` pixels.
    const core::Rect rect{-bleed.left, -bleed.top, size.width / size.scale, size.height / size.scale};
    frame.image = std::make_shared<const renderer::PixelPreviewImage>(snapshot.artboard, rect, std::move(pixels));
    if (request.display_rgba) {
      frame.rgba8 = std::make_shared<const std::vector<std::uint8_t>>(frame.image->srgb_rgba8());
    }
  } catch (const std::exception& error) {
    frame.error = error.what();
  }
  return frame;
}

void OutputPreviewJob::Shared::run(std::stop_token token) {
  // The output renderer lives and dies on this thread.
  renderer::OutputRenderer output;
  for (;;) {
    std::vector<Request> requests;
    std::stop_source source;
    {
      std::unique_lock lock(mutex);
      if (!wake.wait(lock, token, [&] { return pending.has_value(); })) return;
      requests = std::move(*pending);
      pending.reset();
      running = std::stop_source{};
      source = running;
      working = true;
    }
    const auto stop = source.get_token();
    std::stop_callback shutdown(token, [source]() mutable { source.request_stop(); });
    auto frames = std::make_shared<std::vector<Frame>>();
    frames->reserve(requests.size());
    for (auto& request : requests) {
      if (stop.stop_requested()) break;
      frames->push_back(render(output, request, stop));
    }
    std::lock_guard lock(mutex);
    working = false;
    // A superseded set never replaces the newest finished one.
    if (!stop.stop_requested()) finished = std::move(frames);
  }
}

OutputPreviewJob::OutputPreviewJob() : shared_(std::make_shared<Shared>()) {}

OutputPreviewJob::~OutputPreviewJob() {
  if (!shared_->thread.joinable()) return;
  shared_->thread.request_stop();
  shared_->thread.join();
}

void OutputPreviewJob::request(std::vector<Request> requests) {
  auto& s = *shared_;
  {
    // The running set finishes and publishes, so steady edits never starve the
    // preview; only the newest pending set runs after it.
    std::lock_guard lock(s.mutex);
    s.pending = std::move(requests);
  }
  if (!s.thread.joinable()) s.thread = std::jthread([&s](std::stop_token token) { s.run(token); });
  s.wake.notify_one();
}

void OutputPreviewJob::clear() {
  auto& s = *shared_;
  std::lock_guard lock(s.mutex);
  s.pending.reset();
  s.running.request_stop();
  s.finished.reset();
}

std::shared_ptr<const std::vector<OutputPreviewJob::Frame>> OutputPreviewJob::frames() const {
  std::lock_guard lock(shared_->mutex);
  return shared_->finished;
}

bool OutputPreviewJob::busy() const {
  std::lock_guard lock(shared_->mutex);
  return shared_->working || shared_->pending.has_value();
}

OutputPreviewJob::Request capture_output_preview_request(const core::EditorServices& editor,
    const core::ArtboardIntent& artboard, const core::RenderSetting& setting) {
  auto values = core::render_setting_values(artboard, setting);
  if (!core::raster_pixel_output(values.output_preset.format))
    throw std::runtime_error("SVG and PDF settings have no pixel preview");
  OutputPreviewJob::Request request;
  request.upscale = values.output_preset.upscale;
  // Previews show the rendered grid; the canvas or panel zoom enlarges it the same way.
  values.output_preset.upscale = 1;
  // Video and print delivery formats share the raster pipeline; PNG keeps alpha.
  values.output_preset.format = core::OutputFormat::png;
  request.snapshot = application::capture_output_preview(editor, artboard.id, setting.id, values);
  return request;
}

}  // namespace vecto::ui::windows
