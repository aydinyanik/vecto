#pragma once
#include "audio_fx_processor.hpp"
#include "editorial_audio_graph.hpp"
#include <stop_token>

namespace vecto::core {
// Sparse point evaluation: never prepares clip-length control arrays or PCM.
class AudioWaveformGain final {
 public:
  AudioWaveformGain(const Document&, const Uuid&, double start, double end, double fps,
                    std::span<const double> seconds, std::stop_token);
  ~AudioWaveformGain();
  [[nodiscard]] double at(double seconds);
 private:
  Uuid owner_;
  double base_{1.}, fps_{};
  const AnimationTrack* gain_{};
  std::vector<AudioFxControls> chains_;
  std::vector<std::unique_ptr<AudioProbeSampler>> probes_;
  editorial_audio_detail::GraphControls graphs_;
};
}
