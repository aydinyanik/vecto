#include "layer_3d_export_jobs.hpp"

#include "vecto/application/output.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/layer_3d_intent.hpp"
#include "vecto/core/output_intent.hpp"
#include "vecto/core/session_commands.hpp"
#ifdef VECTO_HAS_SOLID_RENDER
#include "layer_3d_export_frame.hpp"
#endif

#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <unordered_set>
#include <stdexcept>
#include <thread>

namespace vecto::ui::windows {
namespace {
namespace fs = std::filesystem;
constinit Layer3DExportFactory export_factory = nullptr;

struct Progress final {
  std::atomic<std::size_t> done{}, total{};
  std::atomic<bool> running{}, succeeded{};
  std::mutex mutex;
  QString message, path;
  QStringList warnings;
  std::stop_source stop;
};
struct Job final {
  core::Uuid layer;
  fs::path file;
  core::Layer3DExportHeader header;
  std::int64_t last{};
  std::unordered_set<core::Uuid> hidden;
  std::shared_ptr<application::OutputSnapshot> snapshot;
  std::shared_ptr<Progress> progress;
};
QString utf8(const fs::path& path) {
  const auto text = path.u8string();
  return QString::fromUtf8(reinterpret_cast<const char*>(text.data()), qsizetype(text.size()));
}
// Objects inside `layer` hidden in the document (Visibility off), for Visible Only off.
void hidden_inside(const core::Document& document, const core::Uuid& node, std::unordered_set<core::Uuid>& hidden) {
  const auto* children = document.children_of(node);
  if (!children) return;
  for (const auto& child : *children) {
    if (const auto* object = document.object_of(child); object && object->visibility == core::Visibility::off)
      hidden.insert(child);
    hidden_inside(document, child, hidden);
  }
}
}  // namespace

void set_layer_3d_export_factory(Layer3DExportFactory factory) noexcept { export_factory = factory; }
bool layer_3d_export_available() noexcept {
#ifdef VECTO_HAS_SOLID_RENDER
  return export_factory != nullptr;
#else
  return false;
#endif
}

struct Layer3DExportJobs::Impl final {
  std::mutex mutex;
  std::condition_variable_any wake;
  std::deque<Job> queue;
  std::map<std::uint32_t, std::shared_ptr<Progress>> progress;  // By layer owner handle.
  std::atomic<std::uint64_t> generation{1};
  std::jthread worker;

  std::shared_ptr<Progress> progress_of(const core::Uuid& layer) {
    auto& slot = progress[layer.handle()];
    if (!slot) slot = std::make_shared<Progress>();
    return slot;
  }
  void run(std::stop_token token);
  void execute(Job& job, std::stop_token stop);
};

void Layer3DExportJobs::Impl::run(std::stop_token token) {
  for (;;) {
    Job job;
    {
      std::unique_lock lock(mutex);
      if (!wake.wait(lock, token, [&] { return !queue.empty(); })) return;
      job = std::move(queue.front());
      queue.pop_front();
    }
    std::stop_source cancellation;
    std::stop_callback shutdown(token, [&] { cancellation.request_stop(); });
    std::stop_callback cancelled(job.progress->stop.get_token(), [&] { cancellation.request_stop(); });
    try {
      execute(job, cancellation.get_token());
      job.progress->succeeded = true;
    } catch (const std::exception& error) {
      std::lock_guard lock(job.progress->mutex);
      job.progress->message = QString::fromUtf8(error.what());
    }
    job.progress->running = false;
    ++generation;
  }
}

void Layer3DExportJobs::Impl::execute([[maybe_unused]] Job& job, [[maybe_unused]] std::stop_token stop) {
#ifdef VECTO_HAS_SOLID_RENDER
  auto& snapshot = *job.snapshot;
  const auto sink = export_factory(job.file, job.header);
  Layer3DExportCollector collector(job.layer, job.header.settings, job.hidden);
  application::OutputEvaluation reuse;
  for (auto frame = job.header.first_frame; frame <= job.last; ++frame) {
    if (stop.stop_requested()) throw std::runtime_error("Export cancelled");
    snapshot.frame = frame;
    core::Document sampled;
    const auto scene = application::evaluate_output(snapshot, stop, {}, &sampled, core::EvaluationQuality::final,
                                                    &reuse, job.snapshot.get());
    if (stop.stop_requested()) throw std::runtime_error("Export cancelled");
    sink->add(collector.collect(scene, sampled, frame, double(frame) / job.header.fps));
    job.progress->done = std::size_t(frame - job.header.first_frame + 1);
    ++generation;
  }
  sink->finish();
  QStringList warnings;
  for (const auto& warning : collector.warnings()) warnings.push_back(QString::fromStdString(warning));
  std::lock_guard lock(job.progress->mutex);
  job.progress->warnings = std::move(warnings);
#else
  throw std::runtime_error("Export 3D Layer needs the path tracer, which this build does not include");
#endif
}

QString Layer3DExportJobs::start(core::EditorServices& editor, const core::Uuid& layer, const fs::path& file) {
  auto& self = *impl_;
  if (!editor.session.document_open()) return QStringLiteral("Open a document first");
  if (!layer_3d_export_available()) return QStringLiteral("Alembic export is not available in this build");
  const auto& document = editor.session.document();
  const auto* intent = document.layers_3d.find(layer);
  if (!intent) return QStringLiteral("Select a 3D Layer");
  const auto* board = document.owning_artboard(layer);
  if (!board) return QStringLiteral("The 3D Layer is not on an artboard");
  if (file.empty()) return QStringLiteral("Choose a file to export to");
  std::shared_ptr<Progress> progress;
  {
    std::lock_guard lock(self.mutex);
    progress = self.progress_of(layer);
  }
  if (progress->running) return QStringLiteral("This 3D Layer is already exporting");
  const auto& settings = intent->export_settings;
  const auto& timeline = document.timeline(board->id);
  Job job;
  job.layer = layer;
  job.file = file;
  job.header.layer_name = std::string(document.name_of(layer));
  job.header.fps = timeline.fps;
  job.header.settings = settings;
  if (settings.range == core::Layer3DExportRange::custom) {
    job.header.first_frame = settings.first_frame;
    job.last = settings.last_frame;
  } else {
    job.header.first_frame = timeline.playback_start;
    job.last = timeline.playback_end;
  }
  if (job.last < job.header.first_frame) return QStringLiteral("The frame range has no frames");
  if (!(job.header.fps > 0)) return QStringLiteral("The artboard has no frame rate");
  auto preset = core::canonical_output_preset(board->output_preset);
  preset.format = core::OutputFormat::png;  // Evaluation only: nothing is rendered.
  try {
    job.snapshot = std::make_shared<application::OutputSnapshot>(application::capture_output(editor, board->id, preset));
  } catch (const std::exception& failure) {
    return QStringLiteral("Cannot export: ") + QString::fromUtf8(failure.what());
  }
  if (!settings.visible_only) {
    // Hidden objects are evaluated like visible ones and written hidden.
    auto& copy = job.snapshot->document;
    hidden_inside(copy, layer, job.hidden);
    if (!job.hidden.empty())
      (void)copy.set_visibility(std::vector<core::Uuid>(job.hidden.begin(), job.hidden.end()), core::Visibility::on);
  }
  job.progress = progress;
  progress->stop = {};
  progress->done = 0;
  progress->total = std::size_t(job.last - job.header.first_frame + 1);
  progress->running = true;
  progress->succeeded = false;
  {
    std::lock_guard lock(progress->mutex);
    progress->message.clear();
    progress->warnings.clear();
    progress->path = utf8(file);
  }
  {
    std::lock_guard lock(self.mutex);
    self.queue.push_back(std::move(job));
  }
  if (!self.worker.joinable()) self.worker = std::jthread([this](std::stop_token token) { impl_->run(token); });
  self.wake.notify_one();
  ++self.generation;
  return {};
}

void Layer3DExportJobs::cancel(const core::Uuid& layer) {
  auto& self = *impl_;
  std::shared_ptr<Progress> progress;
  {
    std::lock_guard lock(self.mutex);
    const auto found = self.progress.find(layer.handle());
    if (found == self.progress.end()) return;
    progress = found->second;
  }
  progress->stop.request_stop();
  ++self.generation;
}

Layer3DExportStatus Layer3DExportJobs::status(const core::Uuid& layer) {
  auto& self = *impl_;
  Layer3DExportStatus result;
  std::shared_ptr<Progress> progress;
  {
    std::lock_guard lock(self.mutex);
    const auto found = self.progress.find(layer.handle());
    if (found == self.progress.end()) return result;
    progress = found->second;
  }
  result.running = progress->running;
  result.succeeded = progress->succeeded;
  result.done = progress->done;
  result.total = progress->total;
  std::lock_guard lock(progress->mutex);
  result.message = progress->message;
  result.path = progress->path;
  result.warnings = progress->warnings;
  return result;
}

std::uint64_t Layer3DExportJobs::generation() const { return impl_->generation; }

Layer3DExportJobs& Layer3DExportJobs::instance() {
  static Layer3DExportJobs jobs;
  return jobs;
}
Layer3DExportJobs::Layer3DExportJobs() : impl_(std::make_unique<Impl>()) {}
Layer3DExportJobs::~Layer3DExportJobs() {
  {
    std::lock_guard lock(impl_->mutex);
    for (auto& [_, progress] : impl_->progress) progress->stop.request_stop();
  }
  if (impl_->worker.joinable()) {
    impl_->worker.request_stop();
    impl_->worker.join();
  }
}
}  // namespace vecto::ui::windows
