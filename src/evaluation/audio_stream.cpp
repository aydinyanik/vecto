#include "vecto/core/audio_stream.hpp"
#include "vecto/core/sound_audio.hpp"
#include "vecto/core/sound_audio_preview.hpp"
#include "audio_fx_processor.hpp"
#include "audio_output_processor.hpp"
#include <algorithm>
#include <cmath>

namespace vecto::core {
std::shared_ptr<const SoundAudioData> AudioStreamSource::peaks() const noexcept { return peaks_.load(); }
void AudioStreamSource::publish_peaks(std::shared_ptr<const SoundAudioData> data) const noexcept { peaks_.store(std::move(data)); }
struct AudioStreamCache::Impl {
  struct Window {
    const SoundAudioData* data{};
    const void* voice{};
    std::shared_ptr<const AudioStreamSource> source;
    std::unique_ptr<AudioStreamReader> reader;
    std::vector<float> samples;
    std::int64_t first{-1};
    std::uint64_t used{};
  };
  std::array<Window, 32> windows;
  struct FxWindow { const void* voice{}; AudioFxVoiceState state; std::uint64_t used{}; };
  std::array<FxWindow, 32> fx;
  std::shared_ptr<const void> mix;
  std::uint64_t block{1};
  const void* voice{};
  std::unique_ptr<AudioOutputProcessor> output;
  std::uint64_t preroll{};
};
AudioStreamCache::AudioStreamCache() : impl_(std::make_unique<Impl>()) {}
AudioStreamCache::~AudioStreamCache() = default;
std::unique_ptr<AudioStreamCache> AudioStreamCache::snapshot() const {
  if (std::ranges::none_of(impl_->fx, [](const auto& w) { return !w.state.filters.empty(); })) return {};
  auto copy = std::make_unique<AudioStreamCache>();
  copy->impl_->mix = impl_->mix; copy->impl_->block = impl_->block;
  // Checkpoints carry running DSP, not rebuildable probe/phase memoization.
  for (std::size_t i = 0; i < impl_->fx.size(); ++i) {
    const auto& from = impl_->fx[i]; auto& to = copy->impl_->fx[i];
    to.voice = from.voice; to.used = from.used;
    to.state.filters = from.state.filters; to.state.carried = from.state.carried;
    to.state.next_seconds = from.state.next_seconds; to.state.last_clip = from.state.last_clip; to.state.rate = from.state.rate;
    to.state.tail_gate = from.state.tail_gate; to.state.tail_cut = from.state.tail_cut;
  }
  if (impl_->output) copy->impl_->output = impl_->output->snapshot(impl_->mix);
  return copy;
}
bool AudioStreamCache::covers(double seconds) const noexcept { return impl_->output && impl_->output->covers(seconds); }
double AudioStreamCache::continuation_seconds() const noexcept { return impl_->output ? impl_->output->continuation_seconds() : 0.; }
std::uint64_t AudioStreamCache::preroll_frames() const noexcept { return impl_->preroll; }
void AudioStreamCache::record_preroll(std::uint64_t frames) noexcept { impl_->preroll += frames; }
const AudioFxVoiceState* AudioStreamCache::find_fx_state(const void* voice) const {
  const auto found = std::ranges::find(impl_->fx, voice, &Impl::FxWindow::voice);
  return found == impl_->fx.end() ? nullptr : &found->state;
}
void AudioStreamCache::carry_output(const AudioStreamCache& source, std::shared_ptr<const void> mix) {
  if (source.impl_->output) impl_->output = source.impl_->output->snapshot(std::move(mix));
}
void AudioStreamCache::begin_block() noexcept { ++impl_->block; }
void AudioStreamCache::begin_voice(const void* identity) noexcept { impl_->voice = identity; }
std::size_t AudioStreamCache::bytes() const noexcept {
  std::size_t bytes = sizeof(Impl);
  for (const auto& window : impl_->windows) bytes += window.samples.capacity() * sizeof(float);
  for (const auto& window : impl_->fx) bytes += window.state.filters.capacity() * sizeof(AudioFxVoiceState::Filter) +
      window.state.carried.capacity() * sizeof(std::pair<std::size_t, AudioFxVoiceState::Filter>);
  for (const auto& window : impl_->fx) {
    for (const auto& filter : window.state.filters) bytes += filter.delay.bytes() + filter.reverb.bytes() + filter.chorus.bytes() + filter.vibrato.bytes();
    for (const auto& [slot, filter] : window.state.carried) { (void)slot; bytes += filter.delay.bytes() + filter.reverb.bytes() + filter.chorus.bytes() + filter.vibrato.bytes(); }
    bytes += window.state.phases.capacity() * sizeof(std::vector<AudioWahPhase>);
    for (const auto& chain : window.state.phases) for (const auto& phase : chain) bytes += phase.bytes();
  }
  if (impl_->output) bytes += impl_->output->bytes();
  return bytes;
}
AudioOutputProcessor& AudioStreamCache::output_processor() {
  if (!impl_->output) impl_->output = std::make_unique<AudioOutputProcessor>();
  return *impl_->output;
}
AudioOutputStatus AudioStreamCache::output_status() const noexcept {
  return impl_->output ? impl_->output->status() : AudioOutputStatus{};
}
AudioFxVoiceState& AudioStreamCache::fx_state(std::shared_ptr<const void> mix, const void* voice, std::size_t filters) {
  if (impl_->mix != mix) { impl_->fx = {}; impl_->mix = std::move(mix); }
  auto found = std::ranges::find(impl_->fx, voice, &Impl::FxWindow::voice);
  if (found == impl_->fx.end()) {
    found = std::ranges::min_element(impl_->fx, {}, &Impl::FxWindow::used);
    *found = {}; found->voice = voice; found->state.filters.resize(filters);
  }
  found->used = impl_->block;
  return found->state;
}
std::array<float, 2> AudioStreamCache::sample(const SoundAudioData& data, double seconds, std::stop_token stop) {
  if (!data.stream) return sound_pcm_at(data, seconds);
  if (!std::isfinite(seconds) || seconds < 0 || seconds >= data.duration) return {};
  const auto identity = impl_->voice ? impl_->voice : &data;
  auto found = std::ranges::find_if(impl_->windows, [&](const auto& w) { return w.voice == identity && w.data == &data && w.source == data.stream; });
  if (found == impl_->windows.end()) {
    found = std::ranges::min_element(impl_->windows, {}, &Impl::Window::used);
    // A render block can straddle a cut between two admitted voices. Its earlier
    // voice is already mixed, so reuse a slot even when all were used this block.
    *found = {};
    found->voice = identity;
    found->data = &data; found->source = data.stream; found->reader = data.stream->open();
    found->samples.resize((std::size_t(data.sample_rate) + 1) * data.channels);
  }
  auto& window = *found;
  window.used = impl_->block;
  auto position = seconds * data.sample_rate;
  if (std::abs(position - std::round(position)) < 1e-6) position = std::round(position);
  const auto frame = static_cast<std::int64_t>(std::floor(position));
  const auto first = frame / data.sample_rate * data.sample_rate;
  if (window.first != first) {
    window.reader->read(first, window.samples, stop);
    window.first = first;
  }
  const auto offset = std::size_t(frame - first) * data.channels;
  std::array<float, 2> result{};
  for (std::size_t c = 0; c < 2; ++c) {
    const auto channel = std::min(c, std::size_t(data.channels - 1));
    const double a = window.samples[offset + channel];
    const double b = frame + 1 >= std::int64_t(std::ceil(data.duration * data.sample_rate)) ? a : window.samples[offset + data.channels + channel];
    result[c] = static_cast<float>(std::clamp(a + (b - a) * (position - std::floor(position)), -1., 1.));
  }
  return result;
}
} // namespace vecto::core
