#pragma once
#include "eyedropper_sampling.hpp"

#include "vecto/application/color_picker.hpp"
#include "vecto/color/display_transform.hpp"
#include "../numeric_field.hpp"
#include "ui_icons.hpp"
#include "mixed_value_widgets.hpp"

#include "screen_color_sampling.hpp"

#include <functional>
#include <QtGui/QColor>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPaintEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtCore/QPointer>
#include <QtWidgets/QPushButton>
#include <QtCore/QRect>
#include <QtCore/QString>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {

// Main windows publish their document editing profile under this property so
// detached pickers can present it without owning editor state.
inline constexpr char kDocumentColorProfileProperty[] = "vectoDocumentColorProfile";

// The active artboard's delivery profile, used for picker gamut feedback.
inline constexpr char kOutputColorProfileProperty[] = "vectoOutputColorProfile";

// ICC-008: the resolved document CMYK profile's name; absent or empty when the
// document has none or it is unresolved (CMYK then uses the uncalibrated fallback).
inline constexpr char kDocumentCmykProfileProperty[] = "vectoDocumentCmykProfile";
inline constexpr char kDocumentCmykProfileDigestProperty[] = "vectoDocumentCmykProfileDigest";

std::optional<core::ColorProfile> window_color_profile(const QWidget& anchor, const char* name);
QString document_cmyk_profile_label(const QWidget& anchor);
QString document_cmyk_profile_digest(const QWidget& anchor);

core::ColorProfile document_color_profile(const QWidget& anchor);

// Without a published output profile, delivery follows the document. A custom ICC
// destination (published as "icc") has no analytic gamut: nullopt, display feedback only.
std::optional<core::ColorProfile> output_color_profile(const QWidget& anchor);

// Swatch/picker presentation of a document color. With an active ICC-002 monitor
// transform the color is encoded for that monitor (CPU form of the canvas model, no
// CMM call); otherwise sRGB. Clipped for display only; authored values never change.
QColor qt_color(core::Color color);

// Process-wide control presentation, published by the window that owns the canvas
// (controls follow the canvas's monitor). Null restores sRGB. UI thread only.
void set_swatch_display_transform(std::shared_ptr<const color::DisplayTransform> transform);
[[nodiscard]] const std::shared_ptr<const color::DisplayTransform>& swatch_display_transform() noexcept;

void paint_checkerboard(QPainter& painter, const QPainterPath& clip,
                               QRect bounds, int cell_size, bool dark = false);

class ColorPreview final : public QWidget {
 public:
  explicit ColorPreview(QWidget* parent = nullptr);
  void setColor(core::Color color);
  void setMixedColor(bool mixed);
  void setEmpty(bool empty);
  void setCornerRadius(int radius);

 protected:
  void paintEvent(QPaintEvent*) override;

 private:
  core::Color color_{226, 55, 188, 255};
  bool mixed_{};
  bool empty_{};
  int radius_{15};
};

class HistoryColorButton final : public QPushButton {
 public:
  explicit HistoryColorButton(QWidget* parent = nullptr);
  void setColor(core::Color color);
  [[nodiscard]] core::Color color() const noexcept;

 protected:
  void paintEvent(QPaintEvent*) override;

 private:
  core::Color color_{};
};

using CompactScrubbableSpinBox = vecto::ui::ScrubbableDoubleSpinBox;

class DesktopColorSamplerOverlay final : public QWidget {
 public:
  struct Callbacks final {
    std::function<void(core::Color)> preview;
    std::function<void(bool, core::Color)> finished;
  };

  DesktopColorSamplerOverlay(core::Color start, Callbacks callbacks);

  bool begin();
  void abort();
  void setStableSamplingSource(bool enabled) { eyedropper_.set_stable_source(enabled); }
  void setEffectInputSampling(EffectInputProvider effects) { eyedropper_.set_effect_input(std::move(effects)); }

 protected:
  void paintEvent(QPaintEvent*) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;

 private:
  void apply_sample(core::Color sampled);
  void finish(bool canceled);
  void complete(bool canceled);

  core::Color color_{};
  Callbacks callbacks_;
  ScreenEyedropper eyedropper_{
      *this, [this](core::Color sampled) { apply_sample(sampled); }, true};
};

class ScreenSamplerButton final : public QPushButton {
 public:
  struct Callbacks final {
    std::function<void()> started;
    std::function<void(core::Color)> preview;
    std::function<void(core::Color)> cancel;
    std::function<void()> finished;
  };

  explicit ScreenSamplerButton(Callbacks callbacks, QWidget* parent = nullptr);
  ~ScreenSamplerButton() override;

  void setColor(core::Color color);
  void cancelSampling(bool restore = true);
  void setStableSamplingSource(bool enabled) { stable_sampling_source_ = enabled; }
  void setEffectInputSampling(EffectInputProvider effects) { effect_input_ = std::move(effects); }

 private:
  void begin_sampling();

  Callbacks callbacks_;
  QPointer<DesktopColorSamplerOverlay> session_;
  quint64 sampling_generation_{};
  core::Color color_{};
  core::Color start_color_{};
  bool stable_sampling_source_{};
  EffectInputProvider effect_input_;
};

}  // namespace vecto::ui::windows
