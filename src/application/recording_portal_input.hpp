#pragma once
#include "recording_input_io.hpp"
#include <deque>
#include <mutex>

namespace vecto::application {
// Framework-free bridge between PipeWire metadata and Qt's application event filter.
// Both producers use steady_clock; only the encoder thread performs file I/O.
class PortalRecordingInput final {
 public:
  using Clock = std::chrono::steady_clock;
  void begin(const std::filesystem::path&, const core::Uuid&, Clock::time_point);
  void pointer(Clock::time_point, int x, int y, CaptureArea crop, bool visible,
               std::vector<std::uint8_t> shape = {});
  void mapping(CaptureArea);
  void button(unsigned button, bool pressed, std::uint32_t native_milliseconds);
  void drain(bool finish = false);
  std::uint64_t finish();
 private:
  struct Event {
    Clock::time_point time;
    core::RecordingInput input;
    std::vector<std::uint8_t> shape;
  };
  void enqueue(Event);
  std::mutex mutex_;
  std::deque<Event> pending_;
  std::ofstream output_, shapes_;
  Clock::time_point origin_{};
  core::RecordingInput pointer_;
  CaptureArea crop_;
  std::vector<std::uint8_t> shape_;
  bool shape_pending_{};
  std::uint64_t count_{}, last_time_{};
  unsigned buttons_{};
  std::size_t queued_bytes_{};
  bool active_{}, overflow_{};
};
}
