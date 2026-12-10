#pragma once
#include "vecto/core/audio_fx.hpp"
#include "vecto/core/sound_beat_map.hpp"
#include "vecto/geometry/path_gradient.hpp"

namespace vecto::core {
struct SoundObjectIntent;
// Borrows the sampled document held by AudioProbeSampler's prepared frame.
struct AudioProbeCurve final {
  geometry::ArcLengthTable curve;
  std::string diagnostic;
  bool valid{};
  const SoundObjectIntent* sound{};
  std::vector<SoundBeatMarker> clip_beats;
  void prepare_beats(const Document&, const Uuid& source);
  [[nodiscard]] double beats(double seconds, AudioProbeLapsPer) const;
  [[nodiscard]] double seconds(double beat, AudioProbeLapsPer) const;
};
}
