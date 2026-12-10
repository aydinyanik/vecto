#include "reaction_diffusion_pattern_map.hpp"

#include "ui_theme_colors.hpp"

#include <QtCore/QCoreApplication>
#include <QtCore/QLineF>
#include <QtCore/QPointer>
#include <QtCore/QThreadPool>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <vector>

namespace vecto::ui::windows {
namespace {

constexpr int kCells = 256;
constexpr int kSteps = 3000;
constexpr double kRingRadius = 6.5;

// One reference image per session, shared by every map. Its simulation runs on the
// thread pool; the inspector paints a plain map until it arrives.
struct PreviewCache final {
  std::mutex mutex;
  QImage image;
  bool started{};
  std::vector<QPointer<QWidget>> waiting;
};

PreviewCache& preview_cache() {
  static PreviewCache cache;
  return cache;
}

void repaint_waiting() {
  auto& cache = preview_cache();
  std::vector<QPointer<QWidget>> waiting;
  {
    std::lock_guard lock(cache.mutex);
    waiting.swap(cache.waiting);
  }
  for (const auto& widget : waiting) {
    if (widget) widget->update();
  }
}

QImage preview_image(QWidget* requester) {
  auto& cache = preview_cache();
  std::lock_guard lock(cache.mutex);
  if (!cache.image.isNull()) return cache.image;
  if (std::ranges::none_of(cache.waiting, [&](const auto& widget) { return widget == requester; })) {
    cache.waiting.emplace_back(requester);
  }
  if (cache.started) return {};
  cache.started = true;
  QThreadPool::globalInstance()->start([] {
    const auto pixels = core::reaction_diffusion_map_preview(kCells, kSteps);
    const int side = kCells;
    QImage image(side, side, QImage::Format_Grayscale8);
    for (int y = 0; y < side; ++y) {
      std::memcpy(image.scanLine(y), pixels.data() + std::size_t(y) * std::size_t(side), std::size_t(side));
    }
    {
      auto& shared = preview_cache();
      std::lock_guard done(shared.mutex);
      shared.image = std::move(image);
    }
    // Widgets are only touched on the GUI thread.
    if (auto* application = QCoreApplication::instance()) {
      QMetaObject::invokeMethod(application, [] { repaint_waiting(); }, Qt::QueuedConnection);
    }
  });
  return {};
}

QColor blend(const QColor& from, const QColor& to, double amount) {
  const double t = std::clamp(amount, 0.0, 1.0);
  return QColor::fromRgbF(float(from.redF() + (to.redF() - from.redF()) * t),
      float(from.greenF() + (to.greenF() - from.greenF()) * t),
      float(from.blueF() + (to.blueF() - from.blueF()) * t), 1.0F);
}

} // namespace

ReactionDiffusionPatternMap::ReactionDiffusionPatternMap(Callbacks callbacks, QWidget* parent)
    : QWidget(parent), callbacks_(std::move(callbacks)) {
  setObjectName("reaction_diffusion.pattern_map");
  setAccessibleName("Reaction Diffusion Pattern Map");
  setFocusPolicy(Qt::ClickFocus);
  setCursor(Qt::CrossCursor);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  setMinimumHeight(120);
}

void ReactionDiffusionPatternMap::setPoints(std::optional<core::ReactionDiffusionMapPoint> a,
    std::optional<core::ReactionDiffusionMapPoint> b) {
  if (a == a_ && b == b_) return;
  a_ = a;
  b_ = b;
  update();
}

QSize ReactionDiffusionPatternMap::sizeHint() const {
  return {220, 200};
}

int ReactionDiffusionPatternMap::heightForWidth(int width) const {
  return std::clamp(width, 120, 200);
}

QRectF ReactionDiffusionPatternMap::mapRect() const {
  const double side = std::max(10.0, std::min<double>(width(), height()) - 2.0);
  return {(width() - side) / 2.0, (height() - side) / 2.0, side, side};
}

QPointF ReactionDiffusionPatternMap::widgetPoint(core::ReactionDiffusionMapPoint point) const {
  const auto r = mapRect();
  return {r.left() + point.x * r.width(), r.top() + (1.0 - point.y) * r.height()};
}

core::ReactionDiffusionMapPoint ReactionDiffusionPatternMap::mapPoint(QPointF position) const {
  const auto r = mapRect();
  return {std::clamp((position.x() - r.left()) / r.width(), 0.0, 1.0),
      std::clamp(1.0 - (position.y() - r.top()) / r.height(), 0.0, 1.0)};
}

void ReactionDiffusionPatternMap::tint() {
  const auto preview = preview_image(this);
  tint_dirty_ = preview.isNull();
  if (preview.isNull()) {
    tinted_ = {};
    return;
  }
  // Interface chrome colors: the patterns read as the theme's text on its field color.
  const auto paper = theme_color(QColor(0x1d, 0x1d, 0x1d), this);
  const auto ink = blend(paper, theme_color(QColor(0xc8, 0xc8, 0xc8), this), 0.62);
  QImage image(preview.size(), QImage::Format_RGB32);
  for (int y = 0; y < preview.height(); ++y) {
    const auto* source = preview.constScanLine(y);
    auto* target = reinterpret_cast<QRgb*>(image.scanLine(y));
    for (int x = 0; x < preview.width(); ++x) target[x] = blend(paper, ink, source[x] / 255.0).rgb();
  }
  tinted_ = std::move(image);
}

void ReactionDiffusionPatternMap::paintEvent(QPaintEvent*) {
  if (tint_dirty_ || tinted_.isNull()) tint();
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setRenderHint(QPainter::SmoothPixmapTransform);
  const auto r = mapRect();
  if (tinted_.isNull()) painter.fillRect(r, theme_color(QColor(0x1d, 0x1d, 0x1d), this));
  else painter.drawImage(r, tinted_);
  painter.setPen(QPen(control_border_color(theme_color(QColor("#3A3A3A"), this), this), 1));
  painter.setBrush(Qt::NoBrush);
  painter.drawRect(r.adjusted(-0.5, -0.5, 0.5, 0.5));
  // The Pattern Mix path: blends travel along this line on the map.
  const auto neutral = theme_color(QColor("#CCCCCC"), this);
  const auto accent = theme_color(QColor("#E8A468"), this);
  const auto shadow = theme_color(QColor(0x1d, 0x1d, 0x1d), this);
  painter.save();
  painter.setClipRect(r);
  if (a_ && b_) {
    QPen path(neutral, 1, Qt::DashLine);
    painter.setPen(path);
    painter.drawLine(widgetPoint(*a_), widgetPoint(*b_));
  }
  const auto ring = [&](const core::ReactionDiffusionMapPoint& point, const QColor& color, const QString& label) {
    const auto centre = widgetPoint(point);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(shadow, 3.5));
    painter.drawEllipse(centre, kRingRadius, kRingRadius);
    painter.setPen(QPen(color, 2));
    painter.drawEllipse(centre, kRingRadius, kRingRadius);
    auto font = painter.font();
    font.setPixelSize(10);
    font.setBold(true);
    painter.setFont(font);
    const QRectF text(centre.x() + kRingRadius, centre.y() - kRingRadius - 12, 14, 12);
    QPainterPath outline;
    outline.addText(text.left(), text.bottom() - 2, font, label);
    painter.setPen(QPen(shadow, 3));
    painter.drawPath(outline);
    painter.fillPath(outline, color);
  };
  if (b_) ring(*b_, neutral, QStringLiteral("B"));
  if (a_) ring(*a_, accent, QStringLiteral("A"));
  painter.restore();
}

void ReactionDiffusionPatternMap::mousePressEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton || drag_) {
    QWidget::mousePressEvent(event);
    return;
  }
  const auto position = event->position();
  // The nearer ring follows the pointer; with neither shown, Pattern A.
  Ring chosen = Ring::a;
  if (a_ && b_) {
    const auto da = QLineF(position, widgetPoint(*a_)).length();
    const auto db = QLineF(position, widgetPoint(*b_)).length();
    chosen = db < da ? Ring::b : Ring::a;
  } else if (b_ && !a_) {
    chosen = Ring::b;
  }
  if (callbacks_.begin && !callbacks_.begin(chosen)) return;
  drag_ = chosen;
  setFocus(Qt::MouseFocusReason);
  if (callbacks_.preview) callbacks_.preview(chosen, mapPoint(position));
  event->accept();
}

void ReactionDiffusionPatternMap::mouseMoveEvent(QMouseEvent* event) {
  if (!drag_) {
    QWidget::mouseMoveEvent(event);
    return;
  }
  if (callbacks_.preview) callbacks_.preview(*drag_, mapPoint(event->position()));
  event->accept();
}

void ReactionDiffusionPatternMap::mouseReleaseEvent(QMouseEvent* event) {
  if (!drag_ || event->button() != Qt::LeftButton) {
    QWidget::mouseReleaseEvent(event);
    return;
  }
  drag_.reset();
  if (callbacks_.commit) callbacks_.commit();
  event->accept();
}

void ReactionDiffusionPatternMap::keyPressEvent(QKeyEvent* event) {
  if (drag_ && event->key() == Qt::Key_Escape) {
    drag_.reset();
    if (callbacks_.cancel) callbacks_.cancel();
    event->accept();
    return;
  }
  QWidget::keyPressEvent(event);
}

void ReactionDiffusionPatternMap::changeEvent(QEvent* event) {
  QWidget::changeEvent(event);
  if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange) {
    tint_dirty_ = true;
    update();
  }
}

} // namespace vecto::ui::windows
