#include "editorial_audio_playback.hpp"
#include "vecto/core/audio_stream.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>

namespace vecto::core {
struct EditorialAudioPlayback::Impl {
  static constexpr std::size_t block_frames = 1024, blocks = 48;
  struct Block {
    std::uint64_t generation{}, first{};
    std::array<float, block_frames * 2> samples{};
    AudioOutputStatus output;
  };
  // Three bounded producer lanes: audible, crossfading, and incoming. Keeping
  // the oldest incoming work alive prevents 60 Hz edits starving preparation;
  // the spare lane coalesces newer edits. The callback only transfers indices.
  struct Lane {
    struct Snapshot {
      std::shared_ptr<const EditorialAudioMix> mix;
      std::unique_ptr<AudioStreamCache> cache;
      std::uint64_t first{}, generation{};
      double origin{};
    };
    // One immutable snapshot per canonical output page, plus boundary slack.
    std::array<std::shared_ptr<const Snapshot>, 15> snapshots;
    std::mutex snapshot_mutex;
    std::size_t snapshot_write{};
    Lane* donor{};
    std::array<Block, blocks> ring;
    std::atomic_uint64_t read{}, written{}, requested{}, prepared{};
    std::atomic_size_t resident{};
    std::atomic_uint64_t preroll{}, handoffs{};
    std::atomic_bool enabled{};
    mutable std::mutex mutex;
    std::condition_variable_any wake;
    std::shared_ptr<const EditorialAudioMix> mix;
    double origin{};
    std::string error;
    std::stop_source decode_stop;
    std::jthread worker;
    ~Lane() { worker.request_stop(); wake.notify_all(); }
    void request(std::shared_ptr<const EditorialAudioMix> next, double seconds, std::uint64_t generation, Lane* source = nullptr) {
      std::lock_guard lock(mutex);
      decode_stop.request_stop(); decode_stop = std::stop_source{};
      mix = std::move(next); origin = seconds; donor = source; error.clear(); prepared.store(0);
      read.store(written.load(std::memory_order_acquire), std::memory_order_release);
      enabled.store(bool(mix)); requested.store(generation, std::memory_order_release); wake.notify_one();
    }
    void run(std::stop_token stop, const std::atomic_uint64_t& consumed) {
      std::stop_callback cancel(stop, [this] { std::lock_guard lock(mutex); decode_stop.request_stop(); });
      std::uint64_t generation{}, next_frame{};
      std::shared_ptr<const EditorialAudioMix> current;
      std::unique_ptr<AudioStreamCache> cache;
      double start{}; std::stop_token decode_token;
      while (!stop.stop_requested()) {
        try {
          if (generation != requested.load(std::memory_order_acquire)) {
            std::shared_ptr<const EditorialAudioMix> next;
            Lane* source{};
            {
              std::lock_guard lock(mutex);
              generation = requested.load(); next = mix; start = origin; source = donor;
              decode_token = decode_stop.get_token(); next_frame = consumed.load();
            }
            current = std::move(next);
            cache = std::make_unique<AudioStreamCache>();
            preroll.store(0); handoffs.store(0);
            decltype(snapshots) retired;
            {
              std::lock_guard lock(snapshot_mutex);
              retired.swap(snapshots); snapshot_write = 0;
            }
            if (source && current) {
              std::shared_ptr<const Snapshot> saved;
              {
                std::lock_guard lock(source->snapshot_mutex);
                for (const auto& candidate : source->snapshots) {
                  if (!candidate || candidate->origin != start || candidate->generation != source->requested.load()) continue;
                  const auto at = start + double(std::max(next_frame, candidate->first)) / 48000.;
                  if (candidate->cache->covers(at) && (!saved || candidate->first < saved->first)) saved = candidate;
                }
              }
              if (saved) {
                const auto frame = std::max(next_frame, saved->first);
                if (current->carry_state(*saved->mix, *saved->cache, *cache, start + double(frame) / 48000.)) {
                  next_frame = std::max(frame, static_cast<std::uint64_t>(std::llround((cache->continuation_seconds() - start) * 48000.)));
                  handoffs.store(1);
                }
              }
            }
          }
          const auto write = written.load(std::memory_order_relaxed);
          // An inactive lane resumes only through request(), which notifies under this mutex:
          // its timeout is a backstop. A full ring drains without a notification, so it polls.
          const bool inactive = !current || !enabled.load();
          if (inactive || write - read.load(std::memory_order_acquire) >= blocks) {
            std::unique_lock lock(mutex);
            wake.wait_for(lock, stop, std::chrono::milliseconds(inactive ? 50 : 2),
                          [&] { return generation != requested.load(); });
            continue;
          }
          next_frame = std::max(next_frame, consumed.load(std::memory_order_acquire));
          auto& block = ring[write % blocks];
          current->render(start + double(next_frame) / 48000., block.samples, 48000, *cache, decode_token);
          preroll.store(cache->preroll_frames());
          block.output = cache->output_status();
          // Copy/destruction and this mutex are producer-only, never callback work.
          const auto at = start + double(next_frame + block_frames - 1) / 48000.;
          bool save{};
          {
            std::lock_guard lock(snapshot_mutex);
            const auto& previous = snapshots[(snapshot_write + snapshots.size() - 1) % snapshots.size()];
            save = !previous || previous->generation != generation || !previous->cache->covers(at);
          }
          if (auto checkpoint = save ? cache->snapshot() : nullptr) {
            auto saved = std::make_shared<Snapshot>(); saved->mix = current; saved->cache = std::move(checkpoint);
            saved->first = next_frame + block_frames - 1; saved->generation = generation; saved->origin = start;
            std::shared_ptr<const Snapshot> retired;
            {
              std::lock_guard lock(snapshot_mutex);
              retired = std::exchange(snapshots[snapshot_write++ % snapshots.size()], std::move(saved));
            }
          }
          std::size_t bytes = cache->bytes() + current->preparation().control_bytes;
          {
            std::lock_guard lock(snapshot_mutex);
            for (const auto& saved : snapshots) if (saved) bytes += saved->cache->bytes();
          }
          resident.store(bytes);
          if (generation != requested.load(std::memory_order_acquire)) continue;
          block.generation = generation; block.first = next_frame; next_frame += block_frames;
          written.store(write + 1, std::memory_order_release); prepared.store(generation, std::memory_order_release);
        } catch (const std::exception& failure) {
          std::lock_guard lock(mutex);
          if (generation == requested.load()) {
            try {
              error = failure.what();
            } catch (...) {
              error.clear();
            }
          }
          current.reset();
          cache.reset();
        }
      }
    }
    const Block* at(std::uint64_t clock) noexcept {
      auto index = read.load(std::memory_order_relaxed);
      const auto end = written.load(std::memory_order_acquire), generation = requested.load();
      while (index < end && (ring[index % blocks].generation != generation || ring[index % blocks].first + block_frames <= clock)) ++index;
      read.store(index, std::memory_order_release);
      const auto* block = index < end ? &ring[index % blocks] : nullptr;
      return block && block->first <= clock ? block : nullptr;
    }
    bool covers(std::uint64_t clock, std::size_t count) noexcept {
      if (!at(clock)) return false;
      const auto end = written.load(std::memory_order_acquire);
      const auto& newest = ring[(end - 1) % blocks];
      return newest.generation == requested.load() && newest.first + block_frames >= clock + count;
    }
  };
  std::atomic_uint64_t consumed{};
  std::array<Lane, 3> lanes;
  std::shared_ptr<const EditorialAudioMix> mix;
  std::uint64_t serial{}, transitions{}, underruns{};
  int active{-1}, fading{-1};
  double origin{}, last_time{}, audition_left{};
  bool playing{}, initialized{}, missing{};
  std::array<float, 2> last{}, fade_origin{};
  unsigned crossfade{}, fade_out{}, fade_in{};
  AudioOutputStatus output;
  Impl() {
    for (auto& lane : lanes) lane.worker = std::jthread([this, &lane](std::stop_token stop) { lane.run(stop, consumed); });
  }
  ~Impl() {
    for (auto& lane : lanes) { lane.worker.request_stop(); lane.wake.notify_all(); }
    for (auto& lane : lanes) if (lane.worker.joinable()) lane.worker.join();
  }
  void reset(std::shared_ptr<const EditorialAudioMix> next, double seconds) {
    consumed.store(0); active = fading = -1; crossfade = 0;
    mix = next; origin = seconds; missing = false; last = {}; fade_out = fade_in = 0;
    output = {};
    for (auto& lane : lanes) lane.request({}, seconds, ++serial);
    if (next) lanes[0].request(std::move(next), seconds, ++serial);
  }
  void replace(std::shared_ptr<const EditorialAudioMix> next) {
    // Prefer an idle slot, then overwrite only the newest pending generation.
    // The oldest pending generation is allowed to finish while edits continue.
    int slot = -1;
    for (int i = 0; i < 3; ++i) if (i != active && i != fading) {
      if (!lanes[i].enabled.load()) { slot = i; break; }
      if (slot < 0 || lanes[i].requested.load() > lanes[slot].requested.load()) slot = i;
    }
    if (slot >= 0) lanes[slot].request(next, origin, ++serial, active >= 0 ? &lanes[active] : nullptr);
    mix = std::move(next);
  }
};
EditorialAudioPlayback::EditorialAudioPlayback() : impl_(std::make_unique<Impl>()) {}
EditorialAudioPlayback::~EditorialAudioPlayback() = default;
void EditorialAudioPlayback::follow(std::shared_ptr<const EditorialAudioMix> mix, double seconds, bool playing) {
  auto& s = *impl_;
  const auto position = s.origin + double(s.consumed.load()) / 48000.;
  const bool moved = s.initialized && seconds != s.last_time;
  const bool seek = !s.initialized || (playing && !s.playing && s.consumed.load() != 0) ||
      (playing && s.playing ? std::abs(seconds - position) > .08 : moved);
  if (seek) s.reset(std::move(mix), seconds);
  else if (s.mix != mix) s.replace(std::move(mix));
  if (!playing && moved) s.audition_left = .08;
  else if (playing || s.playing) s.audition_left = 0.;
  s.last_time = seconds; s.playing = playing; s.initialized = true;
}
void EditorialAudioPlayback::clear() noexcept {
  auto& s = *impl_; s.reset({}, 0.); s.playing = s.initialized = false; s.audition_left = 0.;
}
void EditorialAudioPlayback::audition(double seconds, double length) noexcept {
  auto& s = *impl_;
  if (s.playing || !s.mix || !std::isfinite(seconds) || !std::isfinite(length) || length <= 0) return;
  s.reset(s.mix, seconds); s.audition_left = std::min(length, 600.);
}
void EditorialAudioPlayback::render(std::span<float> output, std::uint32_t rate) noexcept {
  auto& s = *impl_; std::ranges::fill(output, 0.f);
  s.output.reached_ceiling = s.output.clamped = false;
  s.output.input_peak = s.output.output_peak = 0.;
  if (rate != 48000 || (!s.playing && s.audition_left <= 0)) return;
  auto clock = s.consumed.load(std::memory_order_relaxed);
  constexpr unsigned fade_frames = 240;
  const auto count = s.playing ? output.size() / 2 : std::min(output.size() / 2, std::size_t(std::ceil(s.audition_left * rate)));
  for (std::size_t i = 0; i < count; ++i, ++clock) {
    if (s.fading < 0) {
      int ready = s.active;
      for (int lane = 0; lane < 3; ++lane) if (lane != s.active && s.lanes[lane].enabled.load() &&
          (ready < 0 || s.lanes[lane].requested.load() > s.lanes[ready].requested.load()) &&
          s.lanes[lane].covers(clock, s.active < 0 ? 1 : fade_frames + Impl::block_frames)) ready = lane;
      if (ready != s.active) {
        s.fading = s.active; s.active = ready;
        if (s.fading >= 0) { s.crossfade = fade_frames; ++s.transitions; }
        for (int lane = 0; lane < 3; ++lane) if (lane != s.active && lane != s.fading &&
            s.lanes[lane].requested.load() < s.lanes[s.active].requested.load()) s.lanes[lane].enabled.store(false);
      }
    }
    // First start/seek holds its exact origin until prepared. Live edits never
    // enter this path: the old producer remains audible at the advancing clock.
    if (s.active < 0) return;
    const auto* block = s.lanes[s.active].at(clock);
    const auto* old = s.fading >= 0 ? s.lanes[s.fading].at(clock) : nullptr;
    for (const auto* source : {block, old}) if (source) {
      s.output.reached_ceiling |= source->output.reached_ceiling;
      s.output.clamped |= source->output.clamped;
      s.output.input_peak = std::max(s.output.input_peak, source->output.input_peak);
      s.output.output_peak = std::max(s.output.output_peak, source->output.output_peak);
    }
    const bool available = block != nullptr;
    if (!available && !s.missing) {
      s.missing = true; ++s.underruns; s.fade_out = fade_frames; s.fade_origin = s.last;
    } else if (available && s.missing) {
      s.missing = false; s.fade_in = fade_frames; s.fade_origin = s.last;
    }
    for (unsigned c = 0; c < 2; ++c) {
      float value{};
      if (block) {
        value = block->samples[std::size_t(clock - block->first) * 2 + c];
        if (old && s.crossfade) value = std::lerp(old->samples[std::size_t(clock - old->first) * 2 + c], value,
            float(fade_frames - s.crossfade) / fade_frames);
        if (s.fade_in) value = std::lerp(s.fade_origin[c], value, 1.f - float(s.fade_in) / fade_frames);
      } else if (s.fade_out) value = s.fade_origin[c] * float(s.fade_out - 1) / fade_frames;
      output[i * 2 + c] = value; s.last[c] = value;
    }
    if (s.fade_out) --s.fade_out;
    if (s.fade_in) --s.fade_in;
    if (s.crossfade && !--s.crossfade) { s.lanes[s.fading].enabled.store(false); s.fading = -1; }
  }
  s.consumed.store(clock, std::memory_order_release);
  s.output.ceiling_blocks += s.output.reached_ceiling; s.output.clamped_blocks += s.output.clamped;
  s.output.recent_peak = std::max(s.output.output_peak, s.output.recent_peak * std::exp(-double(count) / (.3 * rate)));
  s.audition_left = std::max(0., s.audition_left - double(count) / rate);
}
AudioOutputStatus EditorialAudioPlayback::output_status() const noexcept { return impl_->output; }
EditorialAudioStreamStatus EditorialAudioPlayback::status() const {
  const auto& s = *impl_; EditorialAudioStreamStatus status;
  status.underruns = s.underruns; status.transitions = s.transitions; status.resident_bytes = sizeof(Impl);
  std::uint64_t newest{};
  if (s.active >= 0) status.generation = s.lanes[s.active].requested.load();
  for (int i = 0; i < 3; ++i) {
    const auto& lane = s.lanes[i]; std::lock_guard lock(lane.mutex);
    status.resident_bytes += lane.resident.load();
    if (lane.enabled.load() && lane.requested.load() > newest) {
      newest = lane.requested.load();
      status.ready = lane.prepared.load() == lane.requested.load();
      status.buffered_frames = (lane.written.load() - lane.read.load()) * Impl::block_frames;
      status.preroll_frames = lane.preroll.load(); status.state_handoffs = lane.handoffs.load();
    }
    if (lane.enabled.load() && lane.requested.load() > status.generation) status.pending_generation = std::max(status.pending_generation, lane.requested.load());
    if (!lane.error.empty()) status.error = lane.error;
  }
  return status;
}
} // namespace vecto::core
