#include "particle_cache_jobs.hpp"
#include "../../renderer/particles_3d_bake.hpp"
#include "vecto/application/output.hpp"
#include "vecto/core/authored_property.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/layer_3d_scene.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/output_intent.hpp"
#include "vecto/core/playback_cache.hpp"
#include "vecto/core/property_commands.hpp"
#include "vecto/core/evaluation_commands.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include <QtCore/QCoreApplication>
#include <QtCore/QMetaObject>
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <thread>

namespace vecto::ui::windows {
namespace {
namespace fs = std::filesystem;
constinit ParticlePointsFactory points_factory = nullptr;
struct Progress final {
  std::atomic<std::size_t> done{}, total{};
  std::atomic<bool> running{}, exporting{};
  std::mutex mutex;
  QString message;
  std::stop_source stop;
};
struct Job final {
  core::EditorServices* editor{};
  core::Uuid document, system;
  std::string name;
  fs::path cache, alembic;
  bool bake{};      // Simulate and write the cache; otherwise export the existing one.
  bool enable{};    // Turn Use Cache on when the bake finishes.
  std::int64_t first{}, last{};
  std::shared_ptr<application::OutputSnapshot> snapshot;
  std::shared_ptr<Progress> progress;
};
QString utf8(const fs::path& path) {
  const auto text = path.u8string();
  return QString::fromUtf8(reinterpret_cast<const char*>(text.data()), qsizetype(text.size()));
}
// The System's evaluated particle frame in an output scene (its 3D Layer or the artboard).
std::shared_ptr<const core::Particle3DFrame> system_frame(const core::EvaluatedScene& scene, const core::Uuid& system) {
  if (!scene.layers_3d) return {};
  const auto find = [&](const std::vector<core::Layer3DPaintCommand>& program) -> std::shared_ptr<const core::Particle3DFrame> {
    for (const auto& command : program)
      if (command.particles && command.particles->owner == system && !command.particles->splats) return command.particles;
    return {};
  };
  if (auto found = find(scene.layers_3d->outer_program)) return found;
  for (const auto& layer : scene.layers_3d->layers)
    if (auto found = find(layer.body_program)) return found;
  return {};
}
void stopped(Progress& progress, const QString& message) {
  std::lock_guard lock(progress.mutex);
  if (progress.message.isEmpty()) progress.message = message;
}
}  // namespace

void set_particle_points_factory(ParticlePointsFactory factory) noexcept { points_factory = factory; }
bool particle_points_export_available() noexcept { return points_factory != nullptr; }

struct ParticleCacheJobs::Impl final {
  std::mutex mutex;
  std::condition_variable_any wake;
  std::deque<Job> queue;
  std::map<std::uint32_t, std::shared_ptr<Progress>> progress; // By System handle.
  std::atomic<std::uint64_t> generation{1};
  std::jthread worker;

  std::shared_ptr<Progress> progress_of(const core::Uuid& system) {
    auto& slot = progress[system.handle()];
    if (!slot) slot = std::make_shared<Progress>();
    return slot;
  }
  void run(std::stop_token token);
  void execute(Job& job, std::stop_token stop);
  QString queue_job(core::EditorServices&, const core::Uuid& system, bool bake, const fs::path& alembic);
};

void ParticleCacheJobs::Impl::run(std::stop_token token) {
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
    bool completed{};
    try {
      execute(job, cancellation.get_token());
      completed = true;
    } catch (const std::exception& error) {
      stopped(*job.progress, QString::fromUtf8(error.what()));
    }
    job.progress->running = false;
    job.progress->exporting = false;
    ++generation;
    if (!completed || !job.bake) continue;
    // The UI thread adopts the new cache: Use Cache on, and the System re-evaluated so a cache
    // replaced under an unchanged document is drawn at once.
    if (auto* application = QCoreApplication::instance())
      QMetaObject::invokeMethod(application, [this, editor = job.editor, document = job.document, system = job.system,
                                              enable = job.enable] {
        if (!editor->session.document_open() || editor->session.document().id() != document) return;
        const auto* group = editor->session.document().find_group(system);
        if (!group || !group->particles_3d) return;
        if (enable && !group->particles_3d->cache)
          (void)editor->properties.set_target_properties({core::PropertyEdit{std::string(core::kParticle3DCache), true}},
                                                         {system}, "Use 3D Particle Cache");
        if (const auto session = editor->timeline.playback_session()) core::PlaybackCache::instance().clear(session->id);
        editor->evaluation.reevaluate_owners({system});
        ++generation;
      }, Qt::QueuedConnection);
  }
}

void ParticleCacheJobs::Impl::execute(Job& job, std::stop_token stop) {
  std::unique_ptr<ParticlePointsSink> points;
  const auto export_points = [&](const core::Particle3DCacheLayout& layout, const core::Particle3DCacheFrame& record) {
    if (job.alembic.empty()) return;
    if (!points) points = points_factory(job.alembic, job.name, layout);
    points->add(record);
  };
  if (!job.bake) {
    // Export only: the baked cache already holds every frame.
    const auto file = core::open_particle_3d_cache(job.cache);
    if (!file) throw std::runtime_error("The 3D particle cache could not be read; bake it again");
    job.progress->total = file->frames().size();
    for (std::size_t index = 0; index < file->frames().size(); ++index) {
      if (stop.stop_requested()) throw std::runtime_error("Export cancelled");
      const auto record = file->read(index);
      if (!record) throw std::runtime_error("The 3D particle cache could not be read; bake it again");
      export_points(file->layout(), *record);
      job.progress->done = index + 1;
      ++generation;
    }
    if (points) points->finish();
    return;
  }
  // The bake simulates: its private snapshot never plays an existing cache.
  auto& snapshot = *job.snapshot;
  if (const auto* track = snapshot.document.find_raw_only_animation_track(job.system, core::kParticle3DCache))
    (void)snapshot.document.delete_animation_track(track->id);
  (void)core::assign_bound(core::bind_authored_property(core::kParticle3DCache), snapshot.document, job.system,
                           core::AnimationValue{false});
  renderer::Particle3DBaker baker;
  application::OutputEvaluation reuse;
  std::optional<core::Particle3DCacheWriter> writer;
  std::optional<core::Particle3DCacheLayout> layout;
  for (auto frame = job.first; frame <= job.last; ++frame) {
    if (stop.stop_requested()) throw std::runtime_error("Bake cancelled");
    snapshot.frame = frame;
    const auto scene = application::evaluate_output(snapshot, stop, {}, nullptr, core::EvaluationQuality::final, &reuse,
                                                    job.snapshot.get());
    const auto particles = system_frame(scene, job.system);
    if (!particles)
      throw std::runtime_error("The 3D Particle System is not drawn on its artboard during the playback range. "
                               "Make it visible and enabled, then bake again.");
    const auto current = renderer::Particle3DBaker::layout(*particles, job.first,
                                                           snapshot.document.timeline(particles->artboard).fps);
    if (!layout) layout = current;
    if (layout->state_words != current.state_words || layout->trail_words != current.trail_words)
      throw std::runtime_error("Trail objects or particle channels change inside the playback range; keep them the same "
                               "and bake again");
    const auto record = baker.bake(particles);
    if (!writer) writer.emplace(job.cache, *layout);
    writer->add(record);
    export_points(*layout, record);
    job.progress->done = std::size_t(frame - job.first + 1);
    ++generation;
  }
  if (!writer) throw std::runtime_error("Nothing was baked");
  writer->finish();
  if (points) points->finish();
}

QString ParticleCacheJobs::Impl::queue_job(core::EditorServices& editor, const core::Uuid& system, bool bake,
                                           const fs::path& alembic) {
  if (!editor.session.document_open()) return QStringLiteral("Open a document first");
  const auto& document = editor.session.document();
  const auto* group = document.find_group(system);
  if (!group || !group->particles_3d || group->particles_3d->role != core::Particle3DRole::system)
    return QStringLiteral("Select a 3D Particle System");
  const auto* board = document.owning_artboard(system);
  if (!board) return QStringLiteral("The 3D Particle System is not on an artboard");
  auto progress = progress_of(system);
  if (progress->running) return QStringLiteral("This system is already baking or exporting");
  const auto cache = core::particle_3d_cache_path(document.id(), system, !bake);
  if (!cache) return QStringLiteral("No cache location: save the document, or add a cache location in Preferences > Memory & Cache");
  if (!alembic.empty() && !points_factory) return QStringLiteral("Alembic export is not available in this build");
  std::error_code error;
  const bool exists = fs::is_regular_file(*cache, error);
  Job job{&editor, document.id(), system, group->name, *cache, alembic, bake || !exists, bake, 0, 0, {}, progress};
  if (job.bake) {
    const auto& timeline = document.timeline(board->id);
    job.first = timeline.playback_start;
    job.last = timeline.playback_end;
    if (job.last < job.first) return QStringLiteral("The artboard's playback range has no frames");
    auto preset = core::canonical_output_preset(board->output_preset);
    preset.format = core::OutputFormat::png;  // Evaluation only: nothing is rendered.
    try {
      job.snapshot = std::make_shared<application::OutputSnapshot>(application::capture_output(editor, board->id, preset));
    } catch (const std::exception& failure) {
      return QStringLiteral("Cannot bake: ") + QString::fromUtf8(failure.what());
    }
  }
  progress->stop = {};
  progress->done = 0;
  progress->total = job.bake ? std::size_t(job.last - job.first + 1) : 0;
  progress->running = true;
  progress->exporting = !alembic.empty();
  { std::lock_guard lock(progress->mutex); progress->message.clear(); }
  {
    std::lock_guard lock(mutex);
    queue.push_back(std::move(job));
  }
  if (!worker.joinable()) worker = std::jthread([this](std::stop_token token) { run(token); });
  wake.notify_one();
  ++generation;
  return {};
}

ParticleCacheJobs& ParticleCacheJobs::instance() {
  static ParticleCacheJobs jobs;
  return jobs;
}
ParticleCacheJobs::ParticleCacheJobs() : impl_(std::make_unique<Impl>()) {}
ParticleCacheJobs::~ParticleCacheJobs() {
  for (auto& [_, progress] : impl_->progress) progress->stop.request_stop();
  if (impl_->worker.joinable()) {
    impl_->worker.request_stop();
    impl_->worker.join();
  }
}

QString ParticleCacheJobs::bake(core::EditorServices& editor, const core::Uuid& system) {
  return impl_->queue_job(editor, system, true, {});
}
QString ParticleCacheJobs::export_alembic(core::EditorServices& editor, const core::Uuid& system, const fs::path& file) {
  if (file.empty()) return QStringLiteral("Choose an Alembic file");
  return impl_->queue_job(editor, system, false, file);
}
void ParticleCacheJobs::cancel(const core::Uuid& system) {
  std::shared_ptr<Progress> progress;
  bool removed{};
  {
    std::lock_guard lock(impl_->mutex);
    const auto found = impl_->progress.find(system.handle());
    if (found == impl_->progress.end()) return;
    progress = found->second;
    // A job still waiting never starts.
    removed = std::erase_if(impl_->queue, [&](const Job& job) { return job.system == system; }) != 0;
  }
  progress->stop.request_stop();
  if (removed || (progress->running && progress->done == 0)) stopped(*progress, QStringLiteral("Bake cancelled"));
  if (removed) {
    // No worker will publish completion for a job removed from the queue.
    progress->running = false;
    progress->exporting = false;
  }
  ++impl_->generation;
}
QString ParticleCacheJobs::clear(core::EditorServices& editor, const core::Uuid& system) {
  if (!editor.session.document_open()) return QStringLiteral("Open a document first");
  cancel(system);
  const auto document = editor.session.document().id();
  // Every folder that may hold it: the project's, earlier saves' and the cache locations.
  for (auto path = core::particle_3d_cache_path(document, system, true); path;
       path = core::particle_3d_cache_path(document, system, true)) {
    std::error_code error;
    if (!fs::is_regular_file(*path, error)) break;
    core::forget_particle_3d_cache(*path);
    if (!fs::remove(*path, error) || error) return QStringLiteral("The cache file could not be removed");
  }
  {
    std::lock_guard lock(impl_->mutex);
    if (const auto found = impl_->progress.find(system.handle()); found != impl_->progress.end()) {
      std::lock_guard message(found->second->mutex);
      found->second->message.clear();
    }
  }
  if (const auto session = editor.timeline.playback_session()) core::PlaybackCache::instance().clear(session->id);
  editor.evaluation.reevaluate_owners({system});
  ++impl_->generation;
  return {};
}

ParticleCacheSummary ParticleCacheJobs::summary(const core::EditorServices& editor, const core::Uuid& system) {
  ParticleCacheSummary result;
  if (!editor.session.document_open()) return result;
  const auto document = editor.session.document().id();
  if (const auto path = core::particle_3d_cache_path(document, system, true)) {
    result.path = utf8(*path);
    if (const auto file = core::open_particle_3d_cache(*path); file && file->layout().owner == system) {
      result.baked = true;
      result.frames = file->frames().size();
      result.first = file->layout().first_frame;
      result.last = result.first + std::int64_t(result.frames) - 1;
      result.bytes = file->file_bytes();
      for (const auto& entry : file->frames()) result.slot_count = std::max(result.slot_count, entry.slot_count);
    }
  }
  std::shared_ptr<Progress> progress;
  {
    std::lock_guard lock(impl_->mutex);
    if (const auto found = impl_->progress.find(system.handle()); found != impl_->progress.end()) progress = found->second;
  }
  if (progress) {
    result.running = progress->running;
    result.exporting = progress->exporting;
    result.done = progress->done;
    result.total = progress->total;
    std::lock_guard lock(progress->mutex);
    result.message = progress->message;
  }
  return result;
}

std::uint64_t ParticleCacheJobs::generation() const { return impl_->generation.load(); }
}  // namespace vecto::ui::windows
