#include "fx_bake_jobs.hpp"
#include "../../renderer/skia_appearance_probe.hpp"
#include "../../renderer/skia_fx_bake.hpp"
#include "vecto/application/output.hpp"
#include "vecto/core/fx_graph.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/output_intent.hpp"
#include "vecto/core/playback_cache.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/timeline_commands.hpp"
#include "vecto/core/visibility_ranges.hpp"
#include "vecto/image_io/image_io.hpp"
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <thread>

namespace vecto::ui::windows {
namespace {
using Clock = std::chrono::steady_clock;
struct Progress final {
  std::atomic<std::size_t> done{}, total{};
  std::atomic<bool> running{};
  std::mutex mutex;
  QString message;
  std::stop_source stop;
};
struct Job final {
  core::FxBakeAddress address;
  core::FxBakerFormat format{};
  std::vector<std::pair<std::int64_t, core::ContentFingerprint>> frames;
  std::shared_ptr<application::OutputSnapshot> snapshot;
  std::shared_ptr<Progress> progress;
};
const core::EffectEntry* baker_of(const core::Document& document, const core::EffectSelection& selection) {
  const auto* entries = document.effects.effect_entries(selection.definition, selection.effect);
  if (!entries) return nullptr;
  const auto found = std::ranges::find(*entries, selection.effect, &core::EffectEntry::id);
  return found != entries->end() && found->type == core::EffectType::fx_baker ? &*found : nullptr;
}
// The frames a Baker covers on `owner`: its range, where the owner is visible.
std::vector<std::int64_t> range_frames(const core::Document& document, const core::Uuid& owner,
                                       core::FxBakerRange range, std::int32_t current) {
  const auto* board = document.owning_artboard(owner);
  const auto& timeline = board ? board->timeline : document.timeline();
  std::int64_t first = timeline.playback_start, last = timeline.playback_end;
  if (range == core::FxBakerRange::whole_timeline) first = std::min<std::int64_t>(0, first);
  if (range == core::FxBakerRange::current_frame) first = last = current;
  std::vector<std::int64_t> frames;
  for (auto frame = first; frame <= last; ++frame)
    if (core::effective_visibility_at(document, owner, static_cast<double>(frame))) frames.push_back(frame);
  return frames;
}
const core::DrawItem* find_item(const core::EvaluatedScene& scene, const core::Uuid& owner, unsigned depth = 0) {
  if (depth > 32) return nullptr;
  for (const auto& item : scene.items.view()) {
    if (item.owner == owner) return &item;
    if (item.filter_input)
      if (const auto* nested = find_item(*item.filter_input, owner, depth + 1)) return nested;
  }
  return nullptr;
}
std::vector<std::byte> encode_compact(std::span<const std::byte> pixels, std::uint32_t width, std::uint32_t height) {
  return image_io::encode_half_exr_dwaa(pixels, width, height, 45);
}
bool decode_compact(std::span<const std::byte> encoded, std::uint32_t width, std::uint32_t height, std::span<std::byte> pixels) {
  return image_io::decode_half_exr(encoded, width, height, pixels);
}
QString describe(core::FxBakeWriteResult result) {
  switch (result) {
    case core::FxBakeWriteResult::quota_full: return QStringLiteral("Bake stopped: cache quota full");
    case core::FxBakeWriteResult::no_location:
      return QStringLiteral("Bake stopped: no cache location. Add one in Preferences > Memory & Cache.");
    case core::FxBakeWriteResult::failed: return QStringLiteral("Bake stopped: a frame could not be written");
    case core::FxBakeWriteResult::written: break;
  }
  return {};
}
}  // namespace

struct FxBakeJobs::Impl final {
  std::mutex mutex;
  std::condition_variable_any wake;
  std::deque<Job> queue;
  std::map<core::FxBakeAddress, std::shared_ptr<Progress>> progress;
  std::atomic<std::uint64_t> generation{1};
  std::jthread worker;
  // Auto Re-bake
  core::EditorServices* watched{};
  QPointer<QTimer> timer;
  std::uint64_t idle_revision{};
  Clock::time_point idle_since{};

  std::shared_ptr<Progress> progress_of(const core::FxBakeAddress& address) {
    auto& slot = progress[address];
    if (!slot) slot = std::make_shared<Progress>();
    return slot;
  }
  void run(std::stop_token token);
  void bake(Job& job, renderer::FxBakeRenderer& renderer, application::OutputEvaluation& reuse,
            core::AppearanceProbeRenderer& probe, std::stop_token stop);
};

void FxBakeJobs::Impl::run(std::stop_token token) {
  std::optional<renderer::FxBakeRenderer> renderer;
  std::optional<core::AppearanceProbeRenderer> probe;
  application::OutputEvaluation reuse;
  for (;;) {
    Job job;
    {
      std::unique_lock lock(mutex);
      if (!wake.wait(lock, token, [&] { return !queue.empty(); })) return;
      job = std::move(queue.front()); queue.pop_front();
    }
    if (!renderer) renderer.emplace();
    if (!probe) probe = renderer::make_appearance_renderer();
    std::stop_source cancellation;
    std::stop_callback shutdown(token, [&] { cancellation.request_stop(); });
    std::stop_callback cancelled(job.progress->stop.get_token(), [&] { cancellation.request_stop(); });
    try {
      bake(job, *renderer, reuse, *probe, cancellation.get_token());
    } catch (const std::exception& error) {
      std::lock_guard lock(job.progress->mutex);
      if (job.progress->message.isEmpty()) job.progress->message = QStringLiteral("Bake stopped: ") + QString::fromUtf8(error.what());
    }
    job.progress->running = false;
    ++generation;
  }
}

void FxBakeJobs::Impl::bake(Job& job, renderer::FxBakeRenderer& renderer, application::OutputEvaluation& reuse,
                            core::AppearanceProbeRenderer& probe, std::stop_token stop) {
  auto& store = core::FxBakeStore::instance();
  auto& snapshot = *job.snapshot;
  bool drawn{};
  for (const auto& [frame, print] : job.frames) {
    if (stop.stop_requested()) {
      std::lock_guard lock(job.progress->mutex);
      job.progress->message = QStringLiteral("Bake cancelled");
      return;
    }
    snapshot.frame = frame;
    const auto scene = application::evaluate_output(snapshot, stop, probe, nullptr, core::EvaluationQuality::final,
                                                    &reuse, job.snapshot.get());
    if (const auto* item = find_item(scene, job.address.owner)) {
      drawn = true;
      const auto captured = renderer.capture(*item, job.address.baker,
                                             renderer::fx_bake_source_scale(*item, snapshot.size.scale), stop);
      if (!captured) {
        if (stop.stop_requested()) continue;
        std::lock_guard lock(job.progress->mutex);
        job.progress->message = QStringLiteral("Nothing to bake: the input has no bounded extent");
        return;
      }
      if (const auto result = store.write(job.address, frame, print, job.format, *captured);
          result != core::FxBakeWriteResult::written) {
        std::lock_guard lock(job.progress->mutex);
        job.progress->message = describe(result);
        return;
      }
    }
    ++job.progress->done;
    ++generation;
  }
  if (!drawn && !job.frames.empty()) {
    // FX Layers and other owners without their own raster (fx-baker.md "Resolution and quality").
    std::lock_guard lock(job.progress->mutex);
    job.progress->message = QStringLiteral("Nothing to bake: the input has no bounded extent");
  }
}

FxBakeJobs& FxBakeJobs::instance() {
  static FxBakeJobs jobs;
  return jobs;
}
FxBakeJobs::FxBakeJobs() : impl_(std::make_unique<Impl>()) {
  core::FxBakeStore::set_compact_codec({&encode_compact, &decode_compact});
}
FxBakeJobs::~FxBakeJobs() {
  for (auto& [_, progress] : impl_->progress) progress->stop.request_stop();
  if (impl_->worker.joinable()) { impl_->worker.request_stop(); impl_->worker.join(); }
}

QString FxBakeJobs::start(core::EditorServices& editor, const core::EffectSelection& selection, Mode mode,
                          std::size_t* queued) {
  if (queued) *queued = 0;
  if (!editor.session.document_open()) return QStringLiteral("Open a document before baking");
  const auto& document = editor.session.document();
  const auto* baker = baker_of(document, selection);
  if (!baker) return QStringLiteral("Select an FX Baker");
  // A Baker bakes at the top level of an FX stack or as an FX Graph node, not inside an FX Group.
  const auto* entries = document.effects.effect_entries(selection.definition, selection.effect);
  if (baker->group && (!entries || !core::fx_graph_container_of(*entries, *baker)))
    return QStringLiteral("An FX Baker bakes only at the top level of an FX stack or in an FX Graph");
  auto& store = core::FxBakeStore::instance();
  for (const auto& owner : document.appearance.style_owners(selection.definition)) {
    const core::FxBakeAddress address{document.id(), owner, selection.effect};
    auto progress = impl_->progress_of(address);
    if (progress->running) continue;
    const auto stored = store.frames(address);
    std::vector<std::pair<std::int64_t, core::ContentFingerprint>> frames;
    const auto consider = [&](std::int64_t frame) {
      const auto print = core::fx_bake_fingerprint(document, owner, selection.effect, frame);
      if (!print) return;
      const auto found = stored.find(frame);
      const bool valid = found != stored.end() && found->second.fingerprint == *print && found->second.format == baker->fx_baker.format;
      if (!valid) frames.emplace_back(frame, *print);
    };
    if (mode == Mode::rebake_stale) { for (const auto& [frame, info] : stored) consider(frame); }
    else for (const auto frame : range_frames(document, owner, baker->fx_baker.range, editor.timeline.current_frame())) consider(frame);
    if (frames.empty()) continue;
    const auto* board = document.owning_artboard(owner);
    if (!board) return QStringLiteral("The FX Baker's object is not on an artboard");
    auto preset = core::canonical_output_preset(board->output_preset);
    preset.format = core::OutputFormat::png;  // raster pipeline; the bake grid is the source's own
    std::shared_ptr<application::OutputSnapshot> snapshot;
    try {
      snapshot = std::make_shared<application::OutputSnapshot>(application::capture_output(editor, board->id, preset));
    } catch (const std::exception& error) {
      return QStringLiteral("Cannot bake: ") + QString::fromUtf8(error.what());
    }
    progress->stop = {};
    progress->done = 0; progress->total = frames.size(); progress->running = true;
    if (queued) *queued += frames.size();
    { std::lock_guard lock(progress->mutex); progress->message.clear(); }
    std::lock_guard lock(impl_->mutex);
    impl_->queue.push_back({address, baker->fx_baker.format, std::move(frames), std::move(snapshot), progress});
    if (!impl_->worker.joinable()) impl_->worker = std::jthread([impl = impl_.get()](std::stop_token token) { impl->run(token); });
    impl_->wake.notify_one();
  }
  ++impl_->generation;
  return {};
}

void FxBakeJobs::cancel(const core::EffectSelection& selection) {
  std::lock_guard lock(impl_->mutex);
  for (auto& [address, progress] : impl_->progress)
    if (address.baker == selection.effect) progress->stop.request_stop();
  // Jobs still waiting behind another effect's bake never start: Clear does not wait for that bake.
  std::erase_if(impl_->queue, [&](const Job& job) {
    if (job.address.baker != selection.effect) return false;
    job.progress->running = false;
    return true;
  });
  ++impl_->generation;
}

void FxBakeJobs::clear(core::EditorServices& editor, const core::EffectSelection& selection) {
  cancel(selection);
  if (!editor.session.document_open()) return;
  const auto& document = editor.session.document();
  for (const auto& owner : document.appearance.style_owners(selection.definition)) {
    const core::FxBakeAddress address{document.id(), owner, selection.effect};
    // A bake still running for it stops before its next write.
    while (impl_->progress_of(address)->running) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    core::FxBakeStore::instance().clear(address);
  }
  // Cached scenes may still name cleared frames; cached pixels stay correct but are rebuilt live.
  if (const auto session = editor.timeline.playback_session()) core::PlaybackCache::instance().clear(session->id);
  ++impl_->generation;
}

QString FxBakeJobs::folder(const core::EditorServices& editor, const core::EffectSelection& selection) {
  if (!editor.session.document_open()) return {};
  const auto& document = editor.session.document();
  const auto owners = document.appearance.style_owners(selection.definition);
  if (owners.empty()) return {};
  const auto path = core::FxBakeStore::instance().folder({document.id(), owners.front(), selection.effect}, owners.size() > 1);
  return path ? QString::fromStdString(*path) : QString{};
}

FxBakeSummary FxBakeJobs::summary(const core::EditorServices& editor, const core::EffectSelection& selection) {
  FxBakeSummary result;
  if (!editor.session.document_open()) return result;
  const auto& document = editor.session.document();
  const auto* baker = baker_of(document, selection);
  if (!baker) return result;
  auto& store = core::FxBakeStore::instance();
  for (const auto& owner : document.appearance.style_owners(selection.definition)) {
    const core::FxBakeAddress address{document.id(), owner, selection.effect};
    const auto stored = store.frames(address);
    for (const auto& [frame, info] : stored) result.disk_bytes += info.disk_bytes;
    for (const auto frame : range_frames(document, owner, baker->fx_baker.range, editor.timeline.current_frame())) {
      const auto found = stored.find(frame);
      if (found == stored.end()) { ++result.missing; continue; }
      const auto print = core::fx_bake_fingerprint(document, owner, selection.effect, frame);
      ++(print == found->second.fingerprint ? result.baked : result.stale);
    }
    std::lock_guard lock(impl_->mutex);
    if (const auto progress = impl_->progress.find(address); progress != impl_->progress.end()) {
      const auto& value = *progress->second;
      result.running = result.running || value.running;
      result.done += value.done; result.total += value.running ? value.total.load() : 0;
      std::lock_guard message(progress->second->mutex);
      if (!value.message.isEmpty()) result.message = value.message;
    }
  }
  return result;
}

std::vector<std::pair<std::int64_t, FxBakeFrameState>> FxBakeJobs::frame_states(
    const core::EditorServices& editor, const core::EffectSelection& selection) {
  std::vector<std::pair<std::int64_t, FxBakeFrameState>> result;
  if (!editor.session.document_open()) return result;
  const auto& document = editor.session.document();
  const auto* baker = baker_of(document, selection);
  const auto owners = document.appearance.style_owners(selection.definition);
  if (!baker || owners.empty()) return result;
  const core::FxBakeAddress address{document.id(), owners.front(), selection.effect};
  const auto stored = core::FxBakeStore::instance().frames(address);
  for (const auto frame : range_frames(document, owners.front(), baker->fx_baker.range, editor.timeline.current_frame())) {
    const auto found = stored.find(frame);
    auto state = FxBakeFrameState::missing;
    if (found != stored.end())
      state = core::fx_bake_fingerprint(document, owners.front(), selection.effect, frame) == found->second.fingerprint
          ? FxBakeFrameState::baked : FxBakeFrameState::stale;
    result.emplace_back(frame, state);
  }
  return result;
}

void FxBakeJobs::watch(core::EditorServices& editor, QObject& lifetime) {
  if (impl_->timer) return;
  impl_->watched = &editor;
  // This singleton outlives every editor, so the timer belongs to the caller.
  impl_->timer = new QTimer(&lifetime);
  impl_->timer->setInterval(500);
  QObject::connect(impl_->timer, &QTimer::timeout, [this] {
    auto& editor = *impl_->watched;
    if (!editor.session.document_open()) return;
    const auto& document = editor.session.document();
    const auto now = Clock::now();
    if (document.mutation_revision() != impl_->idle_revision) {
      impl_->idle_revision = document.mutation_revision(); impl_->idle_since = now;
      return;
    }
    if (now - impl_->idle_since < std::chrono::seconds(2) || editor.timeline.playing()) return;
    for (const auto& definition : document.appearance.style_definitions())
      for (const auto& effect : definition.effects)
        if (effect.type == core::EffectType::fx_baker && effect.enabled && effect.fx_baker.auto_rebake &&
            (!effect.group || core::fx_graph_container_of(definition.effects, effect)))
          (void)start(editor, {definition.id, effect.id}, Mode::rebake_stale);
    // One pass per idle period: the next edit starts a new one.
    impl_->idle_since = now + std::chrono::hours(24 * 365);
  });
  impl_->timer->start();
}

std::uint64_t FxBakeJobs::generation() const {
  return impl_->generation.load() + core::FxBakeStore::instance().generation();
}
}  // namespace vecto::ui::windows
