#pragma once
#include "audio_fx_processor.hpp"
#include <map>
#include <memory>
#include <stop_token>
namespace vecto::core {
class Document;
class AudioProbeFrames;
// Immutable, bounded control data, prepared off the device lock. Only populated
// effects are stored; the large fixed DSP scratch arrays are not cached.
class AudioFxWindow final {
 public:
  AudioFxWindow(const Document&, const Uuid& clip, std::span<const AudioFxControls>,
      double start, double end, double fps, std::span<const std::int64_t> blocks,
      const AudioFxWindow* previous, std::stop_token,
      const std::shared_ptr<AudioProbeFrames>& frames = {});
  bool read(std::int64_t block, std::span<AudioFxRamp> output) const;
  [[nodiscard]] std::size_t bytes() const noexcept;
  [[nodiscard]] static std::size_t storage_bound(std::span<const AudioFxControls>, std::size_t blocks) noexcept;
 private:
  struct Ramp {
    double wet_from{}, wet_to{};
    std::vector<AudioFxRamp::Effect> effects;
  };
  std::map<std::int64_t, std::vector<Ramp>> blocks_;
};
}
