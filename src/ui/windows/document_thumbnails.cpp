#include "document_thumbnails.hpp"

#include "vecto/application/output.hpp"
#include "vecto/color/processor.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/playback_cache.hpp"
#include "vecto/core/session_commands.hpp"
#include "../../document/project_thumbnail.hpp"
#include "../../renderer/output_path_tracer.hpp"
#include "../../renderer/skia_appearance_probe.hpp"
#include "../../renderer/skia_output.hpp"

#include <QtCore/QBuffer>
#include <QtGui/QColorSpace>
#include <QtGui/QImage>

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <future>
#include <mutex>
#include <optional>
#include <thread>

namespace vecto::ui::windows {

namespace {

// Longest side in pixels. Explorer's largest icon view asks for 256 logical pixels,
// so this stays sharp at 200% display scaling.
constexpr std::uint32_t kThumbnailSide = 512;

// Same Final path as Save Image: evaluate, path-trace 3D Layers, render, then sRGB PNG.
std::string render_png(application::OutputSnapshot snapshot, renderer::OutputRenderer& output,
                       std::stop_token stop) {
  const core::PlaybackForeground cache_paused;  // Same timeline-cache pause as Output.
  const auto width = snapshot.size.width;
  const auto height = snapshot.size.height;
  const auto scale = snapshot.size.scale;
  core::Document sampled;
  const auto scene = application::evaluate_output(snapshot, stop, renderer::make_appearance_renderer(), &sampled);
  const core::Point origin{scene.artboard_bounds.x, scene.artboard_bounds.y};
  renderer::OutputPathTracer tracer;
  const auto traced = tracer.trace(output, scene, sampled, snapshot.artboard, width, height, scale, origin, {}, stop);
  renderer::Layer3DDrawProvider layers;
  if (traced) layers = traced->provider();
  auto rendered = output.render(traced ? traced->scene : scene, width, height, scale, stop, origin,
                                traced ? &layers : nullptr);
  if (stop.stop_requested()) return {};
  color::Processor(color::Direction::working_to_srgb).apply(rendered.rgba, true);
  QImage image(static_cast<int>(width), static_cast<int>(height), QImage::Format_RGBA8888_Premultiplied);
  image.setColorSpace(QColorSpace::SRgb);
  for (std::uint32_t y = 0; y < height; ++y) {
    auto* row = image.scanLine(static_cast<int>(y));
    for (std::uint32_t x = 0; x < width; ++x) {
      for (std::size_t channel = 0; channel < 4; ++channel) {
        const float value = std::clamp(rendered.rgba[std::size_t(y) * width + x][channel], 0.F, 1.F);
        row[x * 4 + channel] = static_cast<unsigned char>(std::lround(value * 255.F));
      }
    }
  }
  QByteArray encoded;
  QBuffer buffer(&encoded);
  buffer.open(QIODevice::WriteOnly);
  if (!image.save(&buffer, "PNG")) return {};
  return std::string(encoded.constData(), static_cast<std::size_t>(encoded.size()));
}

struct Job final {
  DocumentThumbnails::Capture capture;
  std::promise<std::string> result;
  std::stop_source cancel;
};

}  // namespace

struct DocumentThumbnails::State final {
  std::mutex mutex;
  std::condition_variable_any wake;
  std::shared_ptr<Job> pending;
  bool busy{};
  // Declared last: stops and joins before the members it uses are destroyed.
  std::jthread worker{[this](std::stop_token stop) { run(stop); }};

  void run(std::stop_token stop) {
    // One output context, created on first use and kept for later saves.
    std::optional<renderer::OutputRenderer> output;
    for (;;) {
      std::shared_ptr<Job> job;
      {
        std::unique_lock lock(mutex);
        if (!wake.wait(lock, stop, [this] { return pending != nullptr; })) return;
        job = std::exchange(pending, nullptr);
      }
      std::string png;
      {
        // Closing the window and the save's time budget both cancel the render.
        std::stop_callback closing(stop, [&job] { job->cancel.request_stop(); });
        try {
          if (!output) output.emplace();
          png = render_png(*job->capture, *output, job->cancel.get_token());
        } catch (...) {
          png.clear();  // Any failure keeps the previous thumbnail.
        }
      }
      job->result.set_value(std::move(png));
      std::lock_guard lock(mutex);
      busy = false;
    }
  }
};

DocumentThumbnails::DocumentThumbnails() : state_(std::make_unique<State>()) {}

DocumentThumbnails::~DocumentThumbnails() = default;

DocumentThumbnails::Capture DocumentThumbnails::capture(core::EditorServices& editor) {
  try {
    const auto* board = editor.session.document().find_artboard(editor.session.active_artboard_id());
    if (!board) return nullptr;
    core::RasterExportPreset preset;
    preset.format = core::OutputFormat::png;
    preset.sizing = board->width >= board->height ? core::OutputSizing::exact_width
                                                  : core::OutputSizing::exact_height;
    preset.exact_pixels = kThumbnailSide;
    return std::make_shared<const application::OutputSnapshot>(
        application::capture_output(editor, board->id, preset));
  } catch (const std::exception&) {
    return nullptr;
  }
}

std::string DocumentThumbnails::render(Capture capture, const std::filesystem::path& previous,
                                       std::chrono::milliseconds budget) {
  const auto keep_previous = [&previous] {
    return core::project_storage::read_thumbnail(previous).value_or(std::string{});
  };
  if (!capture) return keep_previous();
  auto job = std::make_shared<Job>();
  job->capture = std::move(capture);
  auto result = job->result.get_future();
  {
    std::lock_guard lock(state_->mutex);
    // A render that ran out of time is still stopping; do not queue behind it.
    if (state_->busy) return keep_previous();
    state_->busy = true;
    state_->pending = job;
  }
  state_->wake.notify_one();
  if (result.wait_for(budget) != std::future_status::ready) {
    job->cancel.request_stop();
    return keep_previous();
  }
  auto png = result.get();
  return png.empty() ? keep_previous() : png;
}

}  // namespace vecto::ui::windows
