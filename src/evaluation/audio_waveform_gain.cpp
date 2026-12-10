#include "audio_waveform_gain.hpp"
#include "audio_probe_sampler.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/image_intent.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace vecto::core {
namespace {
template<class T> T sampled(const AnimationTrack* track, double frame, T base) {
  if (track && track->enabled) if (const auto value = sample_track(*track, frame))
    if (const auto* typed = std::get_if<T>(&*value)) return *typed;
  return base;
}
}
AudioWaveformGain::AudioWaveformGain(const Document& d, const Uuid& owner, double start, double end, double fps,
    std::span<const double> seconds, std::stop_token stop) : owner_(owner), fps_(fps) {
  const auto* image = d.raster.find_image(owner);
  base_ = image->video->editorial ? image->video->editorial->gain : 1.;
  gain_ = d.find_raw_only_animation_track(owner, "clip.gain");
  chains_ = compile_audio_fx(d, owner);
  for (const auto& chain : chains_) probes_.push_back(chain.modulated ?
      std::make_unique<AudioProbeSampler>(d, owner, chain.tag, start, end, fps) : nullptr);
  if (d.has_node_graphs()) {
    std::vector<std::pair<std::int32_t, std::int32_t>> ranges;
    ranges.reserve(seconds.size());
    for (const auto time : seconds) {
      const auto frame = std::floor(time * fps);
      if (frame < std::numeric_limits<std::int32_t>::min() || frame >= std::numeric_limits<std::int32_t>::max())
        throw std::runtime_error("Audio waveform graph frame is out of range");
      const auto at = static_cast<std::int32_t>(frame);
      ranges.emplace_back(at, at + 1);
    }
    const editorial_audio_detail::GraphControlTarget target{owner, "clip.gain"};
    graphs_ = editorial_audio_detail::prepare_graph_controls(d, std::span(&target, 1), std::move(ranges), stop);
  }
}
AudioWaveformGain::~AudioWaveformGain() = default;
double AudioWaveformGain::at(double seconds) {
  const auto frame = seconds * fps_;
  auto result = sampled(gain_, frame, base_);
  if (const auto* graph = graphs_.find(owner_, "clip.gain"))
    if (const auto value = graph->sample(frame)) result = *value;
  if (!std::isfinite(result) || result < 0. || result > 4.) result = base_;
  for (std::size_t i = 0; i < chains_.size(); ++i) {
    const auto& chain = chains_[i];
    if (!sampled(chain.enable, frame, chain.enabled)) continue;
    for (const auto& control : chain.effects) {
      if (control.base.kind != AudioEffectKind::gain || !sampled(control.enabled, frame, control.base.enabled)) continue;
      const auto db = std::clamp(sampled(control.gain, frame, control.base.gain_db), kAudioGainFloor, 24.);
      const auto gain = probes_[i] && !control.base.fields.empty() ?
          probes_[i]->value(control.base.id, "gain", db, control.base.filter_mode, frame) :
          db <= kAudioGainFloor ? 0. : std::pow(10., db / 20.);
      result *= gain;
    }
  }
  return result;
}
}
