#pragma once

#include "../windows/async_color_sampling.hpp"
#include "desktop_snapshot.hpp"
#include "../system_cursor.hpp"
#include "vecto/core/material.hpp"

#include <QtWidgets/QApplication>
#include <QtGui/QScreen>
#include <QtGui/QMouseEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QPainter>
#include <QtCore/QMetaObject>
#include <QtCore/QTimer>
#include <QtWidgets/QPushButton>

#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

namespace vecto::ui::windows {

// Explicit desktop sampler. A transparent Qt native overlay owns
// the sampling stroke across the virtual desktop. Underlying applications never
// receive the click, while ordinary pointer movement and a native crosshair stay
// visible. External pixels use one explicit snapshot taken before the overlay
// appears (under XWayland only Vecto's own windows); canvas pixels use the
// registered working-color source so the display view never becomes source intent.
class GradientSamplerButton final : public QPushButton {
 public:
  struct Callbacks final {
    std::function<int()> spacing;
    std::function<void(std::vector<core::GradientSample>)> completed;
    std::function<void()> canceled;
  };

  explicit GradientSamplerButton(Callbacks callbacks, QWidget* parent = nullptr)
      : QPushButton(QStringLiteral("Sample"), parent), callbacks_(std::move(callbacks)) {
    setObjectName(QStringLiteral("GradientSampleButton"));
    setAccessibleName(QStringLiteral("Sample a gradient with the next screen click and drag"));
    setToolTip(QStringLiteral(
        "Click Sample, then drag to sample canvas working color or the external screen "
        "(assumed sRGB); Escape cancels"));
    setCheckable(true);
    connect(this, &QPushButton::clicked, this, [this](bool checked) {
      if (checked) arm(); else cancel();
    });
  }
  ~GradientSamplerButton() override { stop_capture(); }
  void cancelSampling() { if (armed_) cancel(); }
  void setPublicationGuard(std::function<std::function<bool()>()> guard) { guard_factory_ = std::move(guard); }

 private:
  struct Sample final { double distance{}; CanvasColorSample source; };

  bool eventFilter(QObject* object, QEvent* event) override {
    if (object != overlay_) return QPushButton::eventFilter(object, event);
    ScreenPoint point{}; screen_cursor_position(&point);
    if (event->type() == QEvent::KeyPress &&
        static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
      cancel(); return true;
    }
    if (event->type() == QEvent::MouseButtonPress) {
      const auto* mouse = static_cast<QMouseEvent*>(event);
      if (mouse->button() == Qt::RightButton) cancel();
      else if (mouse->button() == Qt::LeftButton) begin_stroke(point);
      return true;
    }
    if (event->type() == QEvent::MouseMove) { continue_stroke(point); return true; }
    if (event->type() == QEvent::MouseButtonRelease &&
        static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
      if (!finishing_ && dragging_) {
        finishing_ = true;
        QTimer::singleShot(0, this, [this, point] { if (armed_) finish_stroke(point); });
      }
      return true;
    }
    return QPushButton::eventFilter(object, event);
  }
  bool create_overlay() {
    overlay_ = new QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint |
        Qt::WindowStaysOnTopHint | Qt::NoDropShadowWindowHint);
    overlay_->setAttribute(Qt::WA_TranslucentBackground);
    overlay_->setCursor(system_cursor(Qt::CrossCursor));
    overlay_->setGeometry(desktop_);
    overlay_->installEventFilter(this);
    overlay_->show(); overlay_->raise(); overlay_->activateWindow();
    overlay_->setFocus(Qt::OtherFocusReason);
    overlay_->grabMouse(system_cursor(Qt::CrossCursor)); overlay_->grabKeyboard();
    return true;
  }

  void arm() {
    publication_valid_ = guard_factory_ ? guard_factory_() : std::function<bool()>{};
    desktop_ = {};
    for (const auto* screen : QGuiApplication::screens()) desktop_ = desktop_.united(screen->geometry());
    if (!snapshot_.capture() || !create_overlay()) { stop_capture(); return; }
    armed_ = true; dragging_ = false; finishing_ = false;
    interval_ = std::clamp(callbacks_.spacing ? callbacks_.spacing() : 12, 1, 128);
    setText(QStringLiteral("Drag to sample…"));
  }
  void begin_stroke(ScreenPoint point) {
    if (!armed_ || dragging_ || finishing_) return;
    dragging_ = true; last_ = point; distance_ = 0.0; until_next_ = interval_;
    samples_.clear(); append_sample(point, 0.0);
  }
  void continue_stroke(ScreenPoint point) {
    if (armed_ && dragging_) sample_segment(point);
  }
  void finish_stroke(ScreenPoint point) {
    if (!armed_ || !dragging_) return;
    sample_segment(point);
    if (distance_ > 1.0e-9 &&
        (samples_.empty() || samples_.back().distance < distance_))
      append_sample(point, distance_);
    dragging_ = false; finishing_ = true;
    if (samples_.size() < 2 || distance_ <= 1.0e-9) { cancel(); return; }
    setText(QStringLiteral("Reading colors…"));
    std::vector<CanvasColorSample> sources;
    for (const auto& sample : samples_) sources.push_back(sample.source);
    readback_.start(sources, [this](auto colors) {
      if (!colors || (publication_valid_ && !publication_valid_())) { cancel(); return; }
      std::vector<core::GradientSample> result;
      for (std::size_t i=0; i<colors->size(); ++i)
        result.push_back({std::clamp(samples_[i].distance/distance_,0.0,1.0),(*colors)[i]});
      result.front().offset=0; result.back().offset=1;
      stop_capture();
      if (callbacks_.completed) callbacks_.completed(std::move(result));
    });
  }

  void cancel() {
    const bool notify = armed_; stop_capture();
    if (notify && callbacks_.canceled) callbacks_.canceled();
  }
  void append_sample(ScreenPoint point, double distance) {
    if (samples_.size() >= 1024U || !desktop_.contains(point.x, point.y)) return;
    const auto canvas = sample_canvas_color(point, overlay_ ? overlay_->winId() : 0);
    if (canvas.claimed) { samples_.push_back({distance, canvas}); return; }
    if (const auto pixel = snapshot_.pixel(QPoint(point.x, point.y)))
      samples_.push_back({distance, {false, core::Color{pixel->red(), pixel->green(), pixel->blue(), 255}}});
  }
  void sample_segment(ScreenPoint current) {
    const double dx = current.x - last_.x, dy = current.y - last_.y;
    const double segment = std::hypot(dx, dy);
    if (segment <= 1.0e-9) return;
    double consumed{};
    while (segment - consumed + 1.0e-9 >= until_next_ && samples_.size() < 1023U) {
      consumed += until_next_;
      const double amount = consumed / segment;
      const ScreenPoint point{static_cast<int>(std::lround(last_.x + dx * amount)),
                        static_cast<int>(std::lround(last_.y + dy * amount))};
      append_sample(point, distance_ + consumed); until_next_ = interval_;
    }
    until_next_ -= segment - consumed; distance_ += segment; last_ = current;
  }
  void stop_capture() {
    readback_.cancel();
    if (overlay_) {
      overlay_->releaseMouse(); overlay_->releaseKeyboard();
      overlay_->removeEventFilter(this); overlay_->hide();
      overlay_->deleteLater(); overlay_ = nullptr;
    }
    snapshot_.reset();
    armed_ = false; dragging_ = false; finishing_ = false; samples_.clear();
    setChecked(false); setText(QStringLiteral("Sample"));
  }

  Callbacks callbacks_;
  std::vector<Sample> samples_;
  ScreenColorReadback readback_;
  std::function<std::function<bool()>()> guard_factory_;
  std::function<bool()> publication_valid_;
  DesktopSnapshot snapshot_;
  QRect desktop_;
  QWidget* overlay_{};
  ScreenPoint last_{};
  double distance_{}, until_next_{};
  int interval_{12};
  bool armed_{}, dragging_{}, finishing_{};
};

}  // namespace vecto::ui::windows
