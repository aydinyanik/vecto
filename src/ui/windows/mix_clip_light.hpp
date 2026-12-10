#pragma once
#include "vecto/core/audio_output_status.hpp"
#include <QtCore/QElapsedTimer>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {
// The final mix's level light beside the editorial audio button: grey silent, green
// signal, amber while the artboard limiter holds the Ceiling, red after a clamp.
class MixClipLight final : public QWidget {
 public:
  explicit MixClipLight(QWidget* parent = nullptr);
  void update_status(const core::AudioOutputStatus&);
  void set_idle();
  QSize sizeHint() const override { return {14, 14}; }
 protected:
  void paintEvent(QPaintEvent*) override;
 private:
  enum class State : std::uint8_t { idle, signal, limiting, clipped };
  State state_{State::idle};
  std::uint64_t ceiling_blocks_{}, clamped_blocks_{};
  QElapsedTimer limited_, clipped_;
};
}  // namespace vecto::ui::windows
