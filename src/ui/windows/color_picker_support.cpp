#include "color_picker_support.hpp"
#include "ui_theme_colors.hpp"
#include "../system_cursor.hpp"

namespace vecto::ui::windows {

std::optional<core::ColorProfile> window_color_profile(const QWidget& anchor, const char* name) {
  for (const QWidget* widget = anchor.window(); widget;
       widget = widget->parentWidget() ? widget->parentWidget()->window() : nullptr) {
    const auto value = widget->property(name);
    if (value.isValid()) return core::parse_color_profile(value.toString().toStdString());
  }
  return std::nullopt;
}

core::ColorProfile document_color_profile(const QWidget& anchor) {
  return window_color_profile(anchor, kDocumentColorProfileProperty).value_or(core::ColorProfile::srgb);
}

QString document_cmyk_profile_label(const QWidget& anchor) {
  for (const QWidget* widget = anchor.window(); widget;
       widget = widget->parentWidget() ? widget->parentWidget()->window() : nullptr)
    if (const auto value = widget->property(kDocumentCmykProfileProperty); value.isValid()) return value.toString();
  return {};
}

QString document_cmyk_profile_digest(const QWidget& anchor) {
  for (const QWidget* widget = anchor.window(); widget;
       widget = widget->parentWidget() ? widget->parentWidget()->window() : nullptr)
    if (const auto value = widget->property(kDocumentCmykProfileDigestProperty); value.isValid())
      return value.toString();
  return {};
}

std::optional<core::ColorProfile> output_color_profile(const QWidget& anchor) {
  for (const QWidget* widget = anchor.window(); widget;
       widget = widget->parentWidget() ? widget->parentWidget()->window() : nullptr)
    if (const auto value = widget->property(kOutputColorProfileProperty); value.isValid() &&
        value.toString() == QStringLiteral("icc")) return std::nullopt;
  return window_color_profile(anchor, kOutputColorProfileProperty).value_or(document_color_profile(anchor));
}

namespace {
std::shared_ptr<const color::DisplayTransform>& active_swatch_transform() {
  static std::shared_ptr<const color::DisplayTransform> transform;
  return transform;
}
}  // namespace

void set_swatch_display_transform(std::shared_ptr<const color::DisplayTransform> transform) {
  active_swatch_transform() = std::move(transform);
}

const std::shared_ptr<const color::DisplayTransform>& swatch_display_transform() noexcept {
  return active_swatch_transform();
}

QColor qt_color(core::Color color) {
  if (const auto& display = active_swatch_transform()) {
    const auto linear = core::color_in_space(color, core::ColorSpace::linear_srgb);
    const auto encoded = display->apply({static_cast<float>(linear.red), static_cast<float>(linear.green),
                                         static_cast<float>(linear.blue), static_cast<float>(linear.alpha)});
    return QColor::fromRgbF(encoded[0], encoded[1], encoded[2], std::clamp(linear.alpha, 0.0, 1.0));
  }
  color = core::color_in_space(color, core::ColorSpace::srgb);
  return QColor::fromRgbF(std::clamp(color.red, 0.0, 1.0), std::clamp(color.green, 0.0, 1.0),
                          std::clamp(color.blue, 0.0, 1.0), color.alpha);
}

void paint_checkerboard(QPainter& painter, const QPainterPath& clip,
                               QRect bounds, int cell_size, bool dark) {
  painter.save();
  painter.setClipPath(clip);
  for (int y = bounds.top(); y <= bounds.bottom(); y += cell_size) {
    for (int x = bounds.left(); x <= bounds.right(); x += cell_size) {
      const bool alternate = ((x - bounds.left()) / cell_size +
                              (y - bounds.top()) / cell_size) & 1;
      painter.fillRect(QRect(x, y, cell_size, cell_size),
                       theme_color(dark ? (alternate ? QColor(71, 71, 71) : QColor(51, 51, 51))
                        : alternate ? QColor(QStringLiteral("#777873"))
                                  : QColor(QStringLiteral("#3E403C"))));
    }
  }
  painter.restore();
}

ColorPreview::ColorPreview(QWidget* parent)
  : QWidget(parent) {
  setToolTip(QStringLiteral("Bounded display swatch preview (the canvas monitor profile when active, otherwise sRGB). Floating authored color is retained; use canvas Color Preview exposure to inspect HDR intensity."));
}

void ColorPreview::setColor(core::Color color) { color_ = color; update(); }

void ColorPreview::setMixedColor(bool mixed) { mixed_ = mixed; update(); }

void ColorPreview::setEmpty(bool empty) { empty_ = empty; update(); }

void ColorPreview::setCornerRadius(int radius) {
  radius_ = radius;
  update();
}

void ColorPreview::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  const QRect bounds = rect();
  QPainterPath shape;
  const qreal radius = ui_corner_radius(radius_, this);
  shape.addRoundedRect(QRectF(bounds), radius, radius);
  if (empty_) { paint_checkerboard(painter, shape, bounds, 10, true); return; }
  if (mixed_) { paint_mixed_color_swatch(painter, bounds, qRound(radius)); return; }
  if (color_.alpha < 1.0) paint_checkerboard(painter, shape, bounds, 10);
  painter.setClipPath(shape);
  painter.fillRect(bounds, qt_color(color_));
}

HistoryColorButton::HistoryColorButton(QWidget* parent)
  : QPushButton(parent) {
  setFixedSize(22, 22);
  setFlat(true);
  setStyleSheet(QStringLiteral(
      "min-width:22px;max-width:22px;min-height:22px;max-height:22px;"
      "padding:0;border:0;background:transparent;"));
  setCursor(system_cursor(Qt::PointingHandCursor));
  setFocusPolicy(Qt::StrongFocus);
}

void HistoryColorButton::setColor(core::Color color) {
  color_ = color;
  setAccessibleName(QStringLiteral("Use history color ") +
                    QString::fromStdString(core::color_hex(color)));
  update();
}

core::Color HistoryColorButton::color() const noexcept { return color_; }

void HistoryColorButton::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  if (hasFocus()) painter.fillRect(rect(), theme_color(QColor(QStringLiteral("#343631"))));
  const QRect bounds = rect().adjusted(2, 2, -2, -2);
  QPainterPath circle; circle.addEllipse(QRectF(bounds));
  if (color_.alpha < 1.0) paint_checkerboard(painter, circle, bounds, 5);
  painter.setClipPath(circle); painter.fillRect(bounds, qt_color(color_));
  painter.setClipping(false);
  if (underMouse()) {
    painter.setPen(QPen(theme_color(QColor(QStringLiteral("#D48643"))), 1.5));
    painter.setBrush(Qt::NoBrush); painter.drawEllipse(QRectF(bounds));
  }
}

DesktopColorSamplerOverlay::DesktopColorSamplerOverlay(core::Color start, Callbacks callbacks)
  : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint |
                         Qt::NoDropShadowWindowHint),
      color_(start), callbacks_(std::move(callbacks)) {
  setAttribute(Qt::WA_TranslucentBackground);
  setAttribute(Qt::WA_DeleteOnClose, false);
  setCursor(system_cursor(Qt::CrossCursor));
}

bool DesktopColorSamplerOverlay::begin() {
  if (!eyedropper_.begin()) return false;
  if (eyedropper_.pick_desktop([this](bool success) { complete(!success); })) return true;
  QRect desktop;
  for (const auto* screen : QGuiApplication::screens()) desktop = desktop.united(screen->geometry());
  setGeometry(desktop); show(); raise(); activateWindow(); setFocus(Qt::OtherFocusReason);
  grabMouse(system_cursor(Qt::CrossCursor)); grabKeyboard(); eyedropper_.sample();
  return true;
}

void DesktopColorSamplerOverlay::abort() { callbacks_ = {}; close(); }

void DesktopColorSamplerOverlay::paintEvent(QPaintEvent*) {}

void DesktopColorSamplerOverlay::mousePressEvent(QMouseEvent* event) { event->accept(); }

void DesktopColorSamplerOverlay::mouseMoveEvent(QMouseEvent* event) { eyedropper_.sample(); event->accept(); }

void DesktopColorSamplerOverlay::mouseReleaseEvent(QMouseEvent* event) {
  if (event->button() == Qt::LeftButton) { eyedropper_.sample(); finish(false); }
  else if (event->button() == Qt::RightButton) finish(true);
  event->accept();
}

void DesktopColorSamplerOverlay::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Escape) { finish(true); event->accept(); return; }
  QWidget::keyPressEvent(event);
}

void DesktopColorSamplerOverlay::apply_sample(core::Color sampled) {
  const auto next = application::with_sampled_rgb(color_, sampled);
  if (next == color_) return;
  color_ = next;
  if (callbacks_.preview) callbacks_.preview(next);
}

void DesktopColorSamplerOverlay::finish(bool canceled) {
  if (canceled) { complete(true); return; }
  eyedropper_.finish([this](bool success) { complete(!success); });
}

void DesktopColorSamplerOverlay::complete(bool canceled) {
  const auto callback = callbacks_.finished;
  callbacks_ = {}; eyedropper_.release(); hide();
  if (callback) callback(canceled, color_);
  deleteLater();
}

ScreenSamplerButton::ScreenSamplerButton(Callbacks callbacks, QWidget* parent)
  : QPushButton(parent), callbacks_(std::move(callbacks)) {
  setFixedSize(28, 28); setCheckable(true);
  set_icon_button(this, u"pipette", QStringLiteral("Pick a color anywhere on screen"),
                  {17, 17});
  connect(this, &QPushButton::clicked, this, [this] {
    const auto generation = sampling_generation_;
    QTimer::singleShot(0, this, [this, generation] {
      if (generation == sampling_generation_ && isVisible() && isEnabled()) begin_sampling();
    });
  });
}

ScreenSamplerButton::~ScreenSamplerButton() {
  if (session_) { session_->abort(); delete session_; }
}

void ScreenSamplerButton::setColor(core::Color color) { color_ = color; }

void ScreenSamplerButton::cancelSampling(bool restore) {
  ++sampling_generation_;
  if (!session_) { setChecked(false); return; }
  const auto original = start_color_;
  session_->abort(); delete session_; session_ = nullptr; setChecked(false);
  if (restore && callbacks_.cancel) callbacks_.cancel(original);
}

void ScreenSamplerButton::begin_sampling() {
  if (session_) return;
  start_color_ = color_;
  QPointer<ScreenSamplerButton> guard(this);
  auto* session = new DesktopColorSamplerOverlay(color_, {
      [guard](core::Color color) {
        if (!guard) return;
        guard->color_ = color;
        if (guard->callbacks_.preview) guard->callbacks_.preview(color);
      },
      [guard](bool canceled, core::Color) {
        if (!guard) return;
        guard->session_ = nullptr; guard->setChecked(false);
        if (canceled && guard->callbacks_.cancel) guard->callbacks_.cancel(guard->start_color_);
        if (guard->callbacks_.finished) guard->callbacks_.finished();
      }});
  session->setStableSamplingSource(stable_sampling_source_);
  session->setEffectInputSampling(effect_input_);
  if (callbacks_.started) callbacks_.started();
  if (!session->begin()) {
    delete session;
    if (callbacks_.finished) callbacks_.finished();
    return;
  }
  session_ = session; setChecked(true);
}

}  // namespace vecto::ui::windows
