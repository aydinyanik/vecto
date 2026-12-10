#include "audio_fx_window.hpp"
#include "audio_probe_sampler.hpp"
#include <algorithm>
#include <stdexcept>
namespace vecto::core {
AudioFxWindow::AudioFxWindow(const Document& d, const Uuid& clip, std::span<const AudioFxControls> chains,
    double start, double end, double fps, std::span<const std::int64_t> blocks,
    const AudioFxWindow* previous, std::stop_token stop, const std::shared_ptr<AudioProbeFrames>& frames) {
  std::vector<std::unique_ptr<AudioProbeSampler>> probes(chains.size());
  std::vector<std::vector<AudioWahPhase>> phases(chains.size());
  for (std::size_t c = 0; c < chains.size(); ++c)
    if (std::ranges::any_of(chains[c].effects, [](const auto& e) {
      return e.base.kind == AudioEffectKind::wah || e.base.kind == AudioEffectKind::distortion || e.base.kind == AudioEffectKind::chorus || e.base.kind == AudioEffectKind::tremolo || e.base.kind == AudioEffectKind::phaser || e.base.kind == AudioEffectKind::vibrato;
    }))
      phases[c].resize(chains[c].effects.size());
  for (std::size_t c = 0; c < chains.size(); ++c) if (chains[c].modulated)
    probes[c] = std::make_unique<AudioProbeSampler>(d, clip, chains[c].tag, start, end, fps, frames);
  const auto seed = [&](std::int64_t block, const std::vector<Ramp>& ramps) {
    for (std::size_t c = 0; c < ramps.size(); ++c)
      for (std::size_t e = 0; e < ramps[c].effects.size(); ++e) {
        const auto& effect = ramps[c].effects[e];
        if (effect.kind != AudioEffectKind::wah && effect.kind != AudioEffectKind::distortion && effect.kind != AudioEffectKind::chorus && effect.kind != AudioEffectKind::tremolo && effect.kind != AudioEffectKind::phaser && effect.kind != AudioEffectKind::vibrato) continue;
        auto& phase = phases[c][e]; phase.rate = 48000; phase.blocks.clear();
        phase.blocks[block] = effect.kind == AudioEffectKind::wah ? effect.wah.phase :
            effect.kind == AudioEffectKind::chorus ? effect.chorus.phase : effect.kind == AudioEffectKind::tremolo ? effect.tremolo.phase :
            effect.kind == AudioEffectKind::phaser ? effect.phaser.phase : effect.kind == AudioEffectKind::vibrato ? effect.vibrato.phase : effect.distortion.phase;
      }
  };
  // Identical controls can reuse an absolute integral even when the next
  // preparation window has moved beyond the previously cached PCM window.
  if (previous && !blocks.empty()) {
    auto lower = previous->blocks_.upper_bound(blocks.front());
    if (lower != previous->blocks_.begin()) { --lower; seed(lower->first, lower->second); }
  }
  for (const auto block : blocks) {
    if (stop.stop_requested()) throw std::runtime_error("Editorial audio preparation cancelled");
    if (previous) if (const auto found = previous->blocks_.find(block); found != previous->blocks_.end()) {
      blocks_.emplace(block, found->second); seed(block, found->second); continue;
    }
    auto& ramps = blocks_[block]; ramps.reserve(chains.size());
    const auto frame = (start + double(block) * kAudioControlFrames / 48000.) * fps;
    for (std::size_t c = 0; c < chains.size(); ++c) {
      const auto ramp = chains[c].ramp(frame, double(kAudioControlFrames) / 48000. * fps, block == 0, 48000, probes[c].get(), phases[c], stop);
      ramps.push_back({ramp.wet_from, ramp.wet_to, {ramp.effects.begin(), ramp.effects.begin() + ramp.count}});
    }
  }
}
bool AudioFxWindow::read(std::int64_t block, std::span<AudioFxRamp> output) const {
  const auto found = blocks_.find(block);
  if (found == blocks_.end() || output.size() != found->second.size()) return false;
  for (std::size_t c = 0; c < output.size(); ++c) {
    const auto& from = found->second[c]; auto& to = output[c];
    to.wet_from = from.wet_from; to.wet_to = from.wet_to; to.count = from.effects.size();
    std::ranges::copy(from.effects, to.effects.begin());
  }
  return true;
}
std::size_t AudioFxWindow::bytes() const noexcept {
  std::size_t result = sizeof(*this);
  for (const auto& [block, ramps] : blocks_) {
    (void)block;
    result += sizeof(block) + sizeof(ramps) + 4 * sizeof(void*) + ramps.capacity() * sizeof(Ramp);
    for (const auto& ramp : ramps) result += ramp.effects.capacity() * sizeof(AudioFxRamp::Effect);
  }
  return result;
}
std::size_t AudioFxWindow::storage_bound(std::span<const AudioFxControls> chains, std::size_t blocks) noexcept {
  auto per_block = sizeof(std::int64_t) + sizeof(std::vector<Ramp>) + 4 * sizeof(void*) + chains.size() * sizeof(Ramp);
  for (const auto& chain : chains) per_block += chain.effects.size() * sizeof(AudioFxRamp::Effect);
  return sizeof(AudioFxWindow) + blocks * per_block;
}
}
