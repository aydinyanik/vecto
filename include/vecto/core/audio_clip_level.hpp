#pragma once
#include <cstddef>
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

namespace vecto::core {
class Document;
struct Uuid;
struct AudioClipLevelSample final {
  double seconds{}; // Column center on the local composition presentation clock.
  float source_minimum{}, source_maximum{};
  double effective_gain{1.}; // Linear Clip Gain times every enabled Gain FX, including Fields.
  float minimum{}, maximum{};
  bool clips{}; // abs(effective peak) > 1; never clamped for display.
};
struct AudioClipLevelEnvelope final {
  std::vector<AudioClipLevelSample> samples;
  bool peaks_pending{}, capped{};
  std::string diagnostic;
  // Potential effect tail after the clip's out-point on the same clock (before mute,
  // visibility and loop clipping), as the editorial mix plays it.
  double clip_end_seconds{}, tail_seconds{};
};
// Non-realtime editor query; uniformly partition [first_seconds,last_seconds)
// on the local composition presentation clock, NOT clip-relative or source time.
// Peaks honor retime and published peak resolution; gain is sampled at the center
// of each column (not a within-column maximum). Filters, fades, mute, output
// limiting and DSP tails are excluded, exactly as for the curve waveform.
// Outside the clip/pending peaks: zero amplitude. Never decodes or waits for PCM.
// At most min(column_count,65536) columns; cancelled queries return no columns.
[[nodiscard]] AudioClipLevelEnvelope audio_clip_level_envelope(const Document&, const Uuid& clip,
    double first_seconds, double last_seconds, std::size_t column_count, std::stop_token = {});
// One bounded repaint entry per visible clip; document and published peaks both
// invalidate it. Return valid until next query; use on one non-audio thread.
class AudioClipLevelEnvelopeCache final {
 public:
  AudioClipLevelEnvelopeCache();
  ~AudioClipLevelEnvelopeCache();
  [[nodiscard]] const AudioClipLevelEnvelope& query(const Document&, const Uuid& clip,
      double first_seconds, double last_seconds, std::size_t column_count, std::stop_token = {});
  // What a repaint draws: an envelope and the interval its columns partition.
  struct Shown final {
    const AudioClipLevelEnvelope* envelope{}; // Null until a first envelope exists.
    double first_seconds{}, last_seconds{};
    bool stale{}; // From an earlier document, interval or column count; a fresh one is being prepared.
  };
  // Same results as query(), except that a miss whose Clip Gain a node graph writes
  // (a graph evaluation per column frame) is prepared on a worker with a document copy.
  // Until it finishes the last finished envelope is shown as stale; `ready` runs on the
  // worker thread after each finished preparation. A newer request waits for the running
  // one, which is still shown. The destructor cancels and waits for the worker.
  [[nodiscard]] Shown query_or_prepare(const Document&, const Uuid& clip,
      double first_seconds, double last_seconds, std::size_t column_count, std::function<void()> ready);
 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}
