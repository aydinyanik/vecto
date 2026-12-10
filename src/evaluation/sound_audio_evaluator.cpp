#include "vecto/core/evaluator.hpp"
#include <algorithm>
#include <stdexcept>
#include <unordered_set>

namespace vecto::core {
void RectangleEvaluator::prune_sound_audio(const Document& document) {
  std::erase_if(sound_audio_, [&](const auto& item) {
    const auto references = [&](const auto& owner) { return sound_audio_key(owner.sound_audio.source) == item.first; };
    return std::ranges::none_of(document.effectors(), references) && std::ranges::none_of(document.fields(), references);
  });
}

void RectangleEvaluator::publish_sound_audio(const Document& document, std::string key,
                                            std::shared_ptr<const SoundAudioData> data) {
  constexpr std::size_t budget = kSoundAudioCacheLimit;
  if (key.empty()) throw std::runtime_error("Audio cache needs a source fingerprint");
  if (data && (data->bytes() > kSoundAudioDataLimit || data->spectra.empty() || !data->hop_samples ||
      !std::isfinite(data->duration) || data->duration <= 0 || data->duration > 600 ||
      data->sample_rate < 8000 || data->sample_rate > 96000 || data->channels < 1 || data->channels > 2))
    throw std::runtime_error("Invalid or oversized Sound analysis");
  std::unordered_set<std::string> referenced;
  for (const auto& effector : document.effectors())
    if (effector.kind == EffectorKind::sound) referenced.insert(sound_audio_key(effector.sound_audio.source));
  for (const auto& field : document.fields()) referenced.insert(sound_audio_key(field.sound_audio.source));
  std::size_t bytes = data ? data->bytes() : 0;
  for (const auto& [existing, value] : sound_audio_)
    if (existing != key && referenced.contains(existing)) bytes += value->bytes();
  if (bytes > budget) throw std::runtime_error("Sound audio cache limit (320 MiB) reached");
  invalidate_playback_cache();
  std::erase_if(sound_audio_, [&](const auto& entry) { return !referenced.contains(entry.first); });
  if (data) sound_audio_[key] = std::move(data); else sound_audio_.erase(key);
  appearance_probe_cache_.reset();
  echo_evaluator_.reset(); extend_stabilization_.reset();
  for (const auto& effector : document.effectors())
    if (sound_audio_key(effector.sound_audio.source) == key) pending_text_invalidations_.push_back(effector.id);
  for (const auto& field : document.fields())
    if (sound_audio_key(field.sound_audio.source) == key) pending_text_invalidations_.push_back(field.id);
}
std::shared_ptr<const SoundAudioData> RectangleEvaluator::sound_audio(const SoundAudioSource& source) const {
  const auto found = sound_audio_.find(sound_audio_key(source));
  return found == sound_audio_.end() ? nullptr : found->second;
}
} // namespace vecto::core
