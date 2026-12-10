#include "startup_splash.hpp"

#include "ui_theme.hpp"
#include "vecto_wordmark.hpp"
#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QFileInfo>
#include <QtCore/QEventLoop>
#include <QtCore/QLocale>
#include <QtGui/QCursor>
#include <QtGui/QGuiApplication>
#include <QtGui/QPainter>
#include <QtGui/QScreen>
#include <QtGui/QShowEvent>
#include <QtGui/QWindow>
#include <algorithm>
#include <utility>

namespace vecto::ui::windows {

StartupSplash::StartupSplash()
    : QWidget(nullptr, Qt::SplashScreen | Qt::FramelessWindowHint |
                           Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus) {
  setObjectName(QStringLiteral("vectoStartupSplash"));
  setWindowTitle(QStringLiteral("Vecto — Starting"));
  setAccessibleName(QStringLiteral("Vecto startup"));
  setAttribute(Qt::WA_TranslucentBackground);
  setAttribute(Qt::WA_ShowWithoutActivating);
  setAttribute(Qt::WA_QuitOnClose, false);
  setFixedSize(520, 296);
  // Use the binary's timestamp, also used by crash reports. __DATE__ would
  // become stale whenever another source changes without recompiling this one.
  const auto built = QFileInfo(QCoreApplication::applicationFilePath()).lastModified();
  const auto date = QLocale(QLocale::English).toString(built.date(), QStringLiteral("d MMM yyyy"));
  build_label_ = QStringLiteral("Version " VECTO_VERSION " · Build date: %1").arg(date);
  set_progress(QStringLiteral("Loading preferences..."), 0.0);
  readiness_timer_.setInterval(16);
  connect(&readiness_timer_, &QTimer::timeout, this, [this] { tick(); });
}

void StartupSplash::start() {
  show();
  // Wayland configures a new surface asynchronously. A single processEvents()
  // can return before that reply, leaving the splash unpainted throughout a
  // long workspace constructor. Run the native handshake while no desktop
  // exists yet, and leave as soon as the exposed splash has been painted.
  QEventLoop exposure;
  connect(&readiness_timer_, &QTimer::timeout, &exposure, [this, &exposure] {
    if (windowHandle() && windowHandle()->isExposed()) {
      repaint();
      exposure.quit();
    }
  });
  exposure.exec(QEventLoop::ExcludeUserInputEvents);
}

void StartupSplash::set_progress(const QString& status, double progress) {
  status_ = status;
  progress_ = std::clamp(progress, 0.0, 1.0);
  setAccessibleDescription(status_ + QLatin1Char('\n') + build_label_ +
                           QStringLiteral("\nCreated by Aydin Yanik"));
  // Startup construction blocks timers. Publish each completed milestone directly
  // instead of rotating an animation that would freeze during that work.
  if (isVisible()) repaint();
}

void StartupSplash::finish_when_ready(QWidget& window, std::function<bool()> readiness) {
  window_ = &window;
  readiness_ = std::move(readiness);
  tick();
}

void StartupSplash::tick() {
  if (readiness_) {
    if (!window_) {
      hide();
      return;
    }
    if (window_->isVisible() && window_->windowHandle() &&
        window_->windowHandle()->isExposed() && readiness_()) {
      set_progress(QStringLiteral("Ready"), 1.0);
      hide();
      return;
    }
  }
}

void StartupSplash::showEvent(QShowEvent* event) {
  QWidget::showEvent(event);
  auto* screen = QGuiApplication::screenAt(QCursor::pos());
  if (!screen) screen = QGuiApplication::primaryScreen();
  if (screen) {
    if (windowHandle()) windowHandle()->setScreen(screen);
    move(screen->availableGeometry().center() - rect().center());
  }
  readiness_timer_.start();
}

void StartupSplash::hideEvent(QHideEvent* event) {
  readiness_timer_.stop();
  readiness_ = {};
  window_.clear();
  QWidget::hideEvent(event);
}

void StartupSplash::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setCompositionMode(QPainter::CompositionMode_Source);
  painter.fillRect(rect(), Qt::transparent);
  painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
  painter.setRenderHint(QPainter::Antialiasing);
  QPainterPath card;
  card.addRoundedRect(QRectF(rect()), ui_corner_radius(24, this), ui_corner_radius(24, this));
  painter.setClipPath(card);
  // Canonical Dark colors go through the shared adapter. In Light these map to
  // the approved warm paper, peach, terracotta and brown-gray mockup palette.
  painter.fillPath(card, theme_color(QColor("#202020")));
  painter.setPen(Qt::NoPen);
  painter.setBrush(theme_color(QColor("#292929")));
  painter.drawEllipse(QRectF(358, 150, 340, 340));

  const auto& outline = vecto_wordmark_outline();
  const auto bounds = outline.boundingRect();
  const qreal wordmark_scale = 224.0 / bounds.width();
  painter.save();
  painter.translate(148, 93);
  painter.scale(wordmark_scale, wordmark_scale);
  painter.translate(-bounds.topLeft());
  painter.fillPath(outline, theme_color(QColor("#F0F0F0")));
  painter.restore();

  const QRectF track(148, 174, 224, 8);
  painter.setPen(Qt::NoPen);
  painter.setBrush(theme_color(QColor("#503321")));
  const qreal track_radius = ui_corner_radius(4, this);
  painter.drawRoundedRect(track, track_radius, track_radius);
  if (progress_ > 0.0) {
    painter.setBrush(theme_color(QColor("#F09A54")));
    painter.drawRoundedRect(QRectF(track.topLeft(), QSizeF(track.width() * progress_, track.height())),
                            track_radius, track_radius);
  }

  auto text_font = font();
  text_font.setPixelSize(12);
  text_font.setWeight(QFont::Normal);
  painter.setFont(text_font);
  painter.setPen(theme_color(QColor("#999999")));
  const QRectF status_rect(24, 208, 472, 26);
  painter.drawText(status_rect, Qt::AlignCenter,
      painter.fontMetrics().elidedText(status_, Qt::ElideRight, static_cast<int>(status_rect.width())));
  text_font.setPixelSize(11);
  painter.setFont(text_font);
  painter.drawText(QRectF(20, 254, 480, 16), Qt::AlignCenter, build_label_);
  painter.drawText(QRectF(20, 270, 480, 16), Qt::AlignCenter, QStringLiteral("Created by Aydin Yanik"));
}

}  // namespace vecto::ui::windows
