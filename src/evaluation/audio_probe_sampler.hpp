#pragma once
#include "vecto/core/audio_probe.hpp"
#include <memory>

namespace vecto::core {
struct AudioProbeCurve;
// Frame inputs that every clip sampler of one preparation would otherwise rebuild:
// the sampled frame document and each probe curve's arc-length table depend only
// on the authored document, the scene frame and the curve. Thread-safe. It holds
// every frame requested through it, so share one only for a bounded window and
// drop it with that preparation. The borrowed immutable document outlives it.
class AudioProbeFrames final {
 public:
  explicit AudioProbeFrames(const Document&);
  ~AudioProbeFrames();
  struct Impl;

 private:
  friend class AudioProbeSampler;
  std::unique_ptr<Impl> impl_;
};
// Worker/export only. Three scene-frame preparations are retained, independent
// of clip length. The borrowed immutable document outlives this sampler.
class AudioProbeSampler final {
 public:
  AudioProbeSampler(const Document&, Uuid owner, Uuid tag, double start, double end, double fps,
                    std::shared_ptr<AudioProbeFrames> frames = {});
  ~AudioProbeSampler();
  [[nodiscard]] AudioProbeStatus status(const Uuid& probe, double frame);
  // Current-frame world geometry/beat map, retained until this sampler prepares
  // three other frames. For non-realtime distance-sampled editor queries.
  [[nodiscard]] const AudioProbeCurve* curve(const Uuid& probe, double frame);
  [[nodiscard]] std::string diagnostic(double frame);
  // Gain returns linear amplitude; other targets return their display units.
  [[nodiscard]] double value(const Uuid& effect, std::string_view parameter, double base,
                             AudioFilterMode mode, double frame);
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}
