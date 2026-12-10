#pragma once
// GPU-aware pacing of the playback cache's background fill (SkiaPlaybackCache::idle).
//
// The fill renders on the canvas' own GPU context and queue, so every fill unit (a completed
// frame, or one chunk of a resumable render) sits in the same queue ahead of the next
// interactive frame. CPU time alone says nothing about that wait: a heavy FX frame at Final
// can record in a few milliseconds and then occupy the GPU for 0.4 s at 4K. The pacer
// counts the GPU work the fill has queued instead: a unit is submitted only while the units
// still in flight plus the next one stay within kQueuedFillGpuMs, so an interactive frame
// never waits behind more than about one display frame of fill work. Cheap frames keep their
// pipelining (up to kFillUnitsInFlight), a heavy frame or chunk runs alone or with one more
// behind it, and nothing ever blocks the calling (UI) thread: completions are observed through
// the units' finished callbacks (GrDirectContext::checkAsyncWorkCompletion).

#include <chrono>
#include <memory>

namespace vecto::renderer {

// GPU work the fill may keep queued ahead of interactive frames, in milliseconds.
inline constexpr double kQueuedFillGpuMs = 16.0;
// Units in flight however cheap: a few hide each frame's fence latency.
inline constexpr unsigned kFillUnitsInFlight = 4;

class FillGpuPacer final {
 public:
  // One submitted unit; complete() it from the unit's GPU finished callback (any thread).
  class Ticket final {
   public:
    Ticket() = default;
    void complete();
    [[nodiscard]] explicit operator bool() const { return bool(state_); }

   private:
    friend class FillGpuPacer;
    struct State;
    std::shared_ptr<State> state_;
    double milliseconds_{};
    std::chrono::steady_clock::time_point submitted_;
  };

  FillGpuPacer();
  // True when another unit may be recorded and submitted now.
  [[nodiscard]] bool ready() const;
  // Units submitted and not yet complete.
  [[nodiscard]] unsigned in_flight() const;
  // Registers a unit about to be submitted, sized by the last observed completion; its own
  // completion then measures it.
  [[nodiscard]] Ticket begin();

 private:
  std::shared_ptr<Ticket::State> state_;
};

}  // namespace vecto::renderer
