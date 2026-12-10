#pragma once
#include "vecto/core/editor_types.hpp"
#include "vecto/core/image_intent.hpp"

#include <QtCore/QRectF>
#include <QtGui/QColor>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <optional>
#include <vector>

class QPainter;
class QTimer;

namespace vecto::core {
class AudioClipLevelEnvelopeCache;
}

namespace vecto::ui::windows {

// One min/max column per device pixel from the peak pyramid, so cost follows the
// time axis's length, not zoom or audio length. Nested-composition sources run on another clock: none.
class TimelineWaveform final {
 public:
  // `frame_at` maps a position along the time axis (x, or y when vertical) to a frame.
  TimelineWaveform(core::EditorServices& editor, std::function<double(double)> frame_at);
  ~TimelineWaveform();
  [[nodiscard]] bool audio_source(const core::Uuid& id) const;
  // Called once per panel paint, including when no audio rows remain.
  void prune();
  void paint(QPainter& painter, const core::Uuid& source, QRectF area, QColor color,
             Qt::Orientation time_axis = Qt::Horizontal);
  // Streamed sources publish peaks from a background pass; a paint that finds them
  // pending asks for one repaint shortly after instead of polling every frame.
  std::function<void()> updated;

 private:
  void paint_effective(QPainter&, const core::Uuid& clip, QRectF area, QColor color, Qt::Orientation time_axis);
  core::EditorServices& editor_;
  std::function<double(double)> frame_at_;
  std::unique_ptr<QTimer> pending_;
  std::optional<std::uint64_t> document_session_;
  std::map<std::string, std::unique_ptr<core::AudioClipLevelEnvelopeCache>> envelopes_;  // one per visible clip
};
}  // namespace vecto::ui::windows
