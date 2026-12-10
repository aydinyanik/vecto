#include "frame_image_export.hpp"

#include "file_browser_dialog.hpp"
#include "vecto/application/output.hpp"
#include "vecto/application/output_encoding.hpp"
#include "vecto/core/artboard_render_settings.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/playback_cache.hpp"
#include "vecto/core/session_commands.hpp"
#include "../../renderer/output_path_tracer.hpp"
#include "../../renderer/skia_appearance_probe.hpp"
#include "../../renderer/skia_output.hpp"

#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QPointer>
#include <QtCore/QSettings>
#include <QtWidgets/QWidget>

#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>

namespace vecto::ui::windows {

namespace {

struct Job final {
  application::OutputSnapshot snapshot;
  std::filesystem::path destination;
};

QString file_name_part(QString text) {
  static const QString invalid = QStringLiteral("/\\:*?\"<>|");
  for (auto& c : text) if (invalid.contains(c) || c.unicode() < 32) c = QLatin1Char('_');
  return text.trimmed();
}

QString suggested_name(const QString& document_path, const QString& artboard, std::int64_t frame) {
  auto document = file_name_part(QFileInfo(document_path).completeBaseName());
  if (document.isEmpty()) document = QStringLiteral("Untitled");
  auto name = document;
  if (const auto board = file_name_part(artboard); !board.isEmpty()) name += QLatin1Char('_') + board;
  const auto number = frame >= 0 ? QStringLiteral("%1").arg(frame, 4, 10, QLatin1Char('0'))
                                 : QString::number(frame);
  return name + QLatin1Char('_') + number + QStringLiteral(".png");
}

// Same Final path as Output: evaluate, path-trace 3D Layers, stream rows to the
// verified PNG encoder, then publish atomically.
void render_job(Job& job, renderer::OutputRenderer& output, std::stop_token stop) {
  const core::PlaybackForeground cache_paused;  // Same timeline-cache pause as Output.
  auto& snapshot = job.snapshot;
  const auto width = snapshot.size.width, height = snapshot.size.height;
  const auto scale = snapshot.size.scale;
  core::Document sampled;
  const auto scene = application::evaluate_output(snapshot, stop, renderer::make_appearance_renderer(), &sampled);
  const core::Point origin{scene.artboard_bounds.x, scene.artboard_bounds.y};
  renderer::OutputPathTracer tracer;
  const auto traced = tracer.trace(output, scene, sampled, snapshot.artboard, width, height, scale, origin, {}, stop);
  renderer::Layer3DDrawProvider layers;
  if (traced) layers = traced->provider();
  const auto& frame = traced ? traced->scene : scene;
  application::OutputPublication publication(job.destination, std::uint64_t(width) * height * 16 + 16ULL * 1024 * 1024);
  (void)application::encode_output_file(publication.file(), width, height, snapshot.preset,
      scene.artboards.front().color, [&](const image_io::OutputRowConsumer& consume) {
        (void)output.render_rows(frame, width, height, scale,
            [&](std::uint32_t y, std::span<const color::Pixel> rows) { consume(y, rows); },
            stop, origin, traced ? &layers : nullptr);
      }, stop, {}, scale * core::document_pixels_per_inch, application::output_color_profile(snapshot),
      traced ? "Vecto path tracer: " + traced->summary : std::string{});
  // The save dialog already confirmed replacing an existing file; publication never overwrites.
  std::filesystem::remove(job.destination);
  publication.commit(stop);
}

}  // namespace

struct FrameImageExport::State final {
  core::EditorServices& editor;
  QPointer<QWidget> parent;
  std::function<void(QString)> status, failed;
  std::mutex mutex;
  std::condition_variable_any wake;
  std::optional<Job> pending;
  bool busy{};
  std::jthread worker;

  void finish(QString message, bool ok) {
    if (!parent) return;
    QMetaObject::invokeMethod(parent, [this, message = std::move(message), ok] {
      { std::lock_guard lock(mutex); busy = false; }
      (ok ? status : failed)(message);
    }, Qt::QueuedConnection);
  }

  void run(std::stop_token stop) {
    // One output context per window, created on first use and kept for later saves.
    std::optional<renderer::OutputRenderer> output;
    for (;;) {
      Job job;
      {
        std::unique_lock lock(mutex);
        if (!wake.wait(lock, stop, [this] { return pending.has_value(); })) return;
        job = std::move(*std::exchange(pending, std::nullopt));
      }
      try {
        if (!output) output.emplace();
        render_job(job, *output, stop);
        finish(QStringLiteral("Saved image %1").arg(QString::fromStdWString(job.destination.filename().wstring())), true);
      } catch (const std::exception& error) {
        finish(QStringLiteral("Save Image failed: %1").arg(QString::fromUtf8(error.what())), false);
      }
    }
  }
};

FrameImageExport::FrameImageExport(core::EditorServices& editor, QWidget* parent,
                                   std::function<void(QString)> status, std::function<void(QString)> failed)
    : state_(std::make_unique<State>(editor, parent, std::move(status), std::move(failed))) {
  state_->worker = std::jthread([state = state_.get()](std::stop_token stop) { state->run(stop); });
}

FrameImageExport::~FrameImageExport() {
  state_->worker.request_stop();
  if (state_->worker.joinable()) state_->worker.join();
}

void FrameImageExport::save(const core::Uuid& artboard, const QString& document_path) {
  auto& s = *state_;
  {
    std::lock_guard lock(s.mutex);
    if (s.busy) { s.failed(QStringLiteral("Save Image is still rendering the previous frame")); return; }
  }
  Job job;
  try {
    const auto* board = s.editor.session.document().find_artboard(artboard);
    if (!board) throw std::runtime_error("The artboard is no longer available");
    // Capture before asking for a location: the image is the frame that was right-clicked.
    auto values = core::artboard_render_values(*board);
    values.output_preset.format = core::OutputFormat::png;
    job.snapshot = application::capture_output(s.editor, artboard, {}, values);
  } catch (const std::exception& error) {
    s.failed(QStringLiteral("Save Image failed: %1").arg(QString::fromUtf8(error.what())));
    return;
  }
  QSettings settings;
  const auto remembered = settings.value(QStringLiteral("canvas/saveImageFolder")).toString();
  const auto* board = job.snapshot.document.find_artboard(job.snapshot.artboard);
  const auto file = run_file_browser(s.parent, {
      .mode = FileBrowserMode::save, .title = QStringLiteral("Save Image"),
      .filters = QStringLiteral("PNG (*.png)"),
      .current_path = QDir(remembered).exists() ? remembered : document_path,
      .suggested_name = suggested_name(document_path, board ? QString::fromStdString(board->name) : QString{},
                                       job.snapshot.frame)});
  if (file.isEmpty()) return;
  settings.setValue(QStringLiteral("canvas/saveImageFolder"), QFileInfo(file).absolutePath());
  job.destination = std::filesystem::path(file.toStdWString());
  {
    std::lock_guard lock(s.mutex);
    s.busy = true;
    s.pending = std::move(job);
  }
  s.wake.notify_one();
  s.status(QStringLiteral("Saving image %1…").arg(QFileInfo(file).fileName()));
}

}  // namespace vecto::ui::windows
