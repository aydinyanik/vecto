#include "audio_probe_curve.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/image_intent.hpp"
#include "vecto/core/sound_audio.hpp"
#include <cmath>

namespace vecto::core {
void AudioProbeCurve::prepare_beats(const Document& d, const Uuid& source) {
  sound = d.find_sound(source);
  if (sound) return;
  const auto* image = d.raster.find_image(source);
  if (!audio_probe_beat_source(d, source) || !image || !image->audio_source) return;
  const auto& beats = image->audio_source->beat_analysis.beats;
  if (beats.size() < 2 || beats.size() > kSoundBeatLimit) return;
  for (std::size_t i = 0; i < beats.size(); ++i)
    if (!std::isfinite(beats[i]) || (i && beats[i] - beats[i - 1] < kSoundBeatGap)) return;
  clip_beats.reserve(beats.size());
  // Source In locates markers on the presentation clock; retiming does not.
  for (const auto time : beats)
    clip_beats.push_back({{}, time + image->video->start_seconds - image->video->source_in});
}
double AudioProbeCurve::beats(double time, AudioProbeLapsPer unit) const {
  double phase = sound ? (sound->sound.timing == SoundRhythmTiming::bpm ? time * sound->sound.bpm / 60. :
      sound_map_beat_at(sound->sound_beats, time)) - sound->sound.offset_beats : sound_map_beat_at(clip_beats, time);
  if (unit == AudioProbeLapsPer::bar) phase /= sound ? double(sound->sound.beats_per_bar) : 4.;
  return phase;
}
double AudioProbeCurve::seconds(double beat, AudioProbeLapsPer unit) const {
  if (unit == AudioProbeLapsPer::bar) beat *= sound ? double(sound->sound.beats_per_bar) : 4.;
  if (!sound) return sound_map_time_at(clip_beats, beat);
  beat += sound->sound.offset_beats;
  return sound->sound.timing == SoundRhythmTiming::bpm ? beat * 60. / sound->sound.bpm :
      sound_map_time_at(sound->sound_beats, beat);
}
}
