#include "mix_clip_light.hpp"
#include "ui_theme_colors.hpp"
#include <QtGui/QPainter>
#include <cmath>

namespace vecto::ui::windows {
MixClipLight::MixClipLight(QWidget* parent) : QWidget(parent) {
  setObjectName("timelineMixClipLight");
  setAccessibleName("Mix level");
  setFixedSize(sizeHint());
  set_idle();
}

void MixClipLight::set_idle() {
  state_ = State::idle;
  setToolTip("Mix level: no editorial audio playing");
  update();
}

void MixClipLight::update_status(const core::AudioOutputStatus& status) {
  // Counters catch short hits between polls; each state then holds briefly so it can be seen.
  if (status.clamped_blocks > clamped_blocks_) clipped_.start();
  if (status.ceiling_blocks > ceiling_blocks_) limited_.start();
  clamped_blocks_ = status.clamped_blocks; ceiling_blocks_ = status.ceiling_blocks;
  const double peak_db = status.recent_peak > 0 ? 20 * std::log10(status.recent_peak) : -INFINITY;
  const auto next = clipped_.isValid() && clipped_.elapsed() < 1500 ? State::clipped
      : limited_.isValid() && limited_.elapsed() < 500 ? State::limiting
      : peak_db > -60 ? State::signal : State::idle;
  const auto level = std::isfinite(peak_db) ? QStringLiteral("%1 dBFS").arg(peak_db, 0, 'f', 1) : QStringLiteral("silent");
  setToolTip(next == State::clipped ? "Mix level: clipped at the output — lower the gain or turn on the Limiter (" + level + ")"
      : next == State::limiting ? "Mix level: the Limiter is holding the Ceiling (" + level + ")"
      : "Mix level: " + level);
  if (next != state_) { state_ = next; update(); }
}

void MixClipLight::paintEvent(QPaintEvent*) {
  // Dark-theme status colours, mapped through the active interface theme.
  const QColor dark = state_ == State::clipped ? QColor("#E2534A") : state_ == State::limiting ? QColor("#E0A23A")
      : state_ == State::signal ? QColor("#5FB86B") : QColor("#5A5D62");
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(Qt::NoPen);
  painter.setBrush(theme_color(dark, this));
  painter.drawEllipse(QRectF(rect()).adjusted(3, 3, -3, -3));
}
}  // namespace vecto::ui::windows
