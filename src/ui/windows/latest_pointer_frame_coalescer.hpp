#pragma once

#include <QtCore/QPointF>
#include <QtCore/QTimer>

#include <cstdint>
#include <functional>
#include <optional>

namespace vecto::ui::windows {

struct PointerFrameMetrics final {
  std::uint64_t samples_received{};
  std::uint64_t updates_applied{};
};

// Retains absolute coordinates so dropping intermediate samples cannot accumulate
// error. A queued single-shot dispatch keeps only the latest sample until the GUI turn
// is idle; the waitable, maximum-latency-one presentation path then provides the actual
// frame bound. Adding a fixed 16 ms timer here costs an extra whole frame before Present.
// Release explicitly flushes the authoritative final pointer.
class LatestPointerFrameCoalescer final {
 public:
  explicit LatestPointerFrameCoalescer(QObject* owner, std::function<void(QPointF)> apply,
                                       bool suppress_duplicate_positions = true);

  void begin_gesture() noexcept;

  void offer(QPointF absolute_pointer);

  void flush(QPointF final_absolute_pointer);

  void discard() noexcept;

  [[nodiscard]] PointerFrameMetrics metrics() const noexcept;

 private:
  void dispatch_pending();

  QTimer timer_;
  std::function<void(QPointF)> apply_;
  std::optional<QPointF> pending_;
  std::optional<QPointF> last_applied_;
  PointerFrameMetrics metrics_;
  bool suppress_duplicate_positions_{true};
};

}  // namespace vecto::ui::windows
