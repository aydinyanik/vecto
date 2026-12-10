#pragma once
#include "async_color_sampling.hpp"
#include "color_control_value.hpp"

#include "vecto/application/color_picker.hpp"
#include "color_picker_support.hpp"
#include "eyedropper_sampling.hpp"
#include "mixed_value_widgets.hpp"
#include "ui_icons.hpp"
#include "swatch_link_ui.hpp"

#include "screen_color_sampling.hpp"

#include <algorithm>
#include <functional>
#include <utility>
#include <vector>
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QCheckBox>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPaintEvent>
#include <QtCore/QPoint>
#include <QtGui/QResizeEvent>
#include <QtCore/QString>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {

class AppearanceToggle final : public QCheckBox {
 public:
  explicit AppearanceToggle(QString role, QWidget* parent = nullptr);

 protected:
  bool hitButton(const QPoint& position) const override;
  void nextCheckState() override;
  void paintEvent(QPaintEvent*) override;

 private:
  QString role_;
};

class AppearanceColorSampler final : public QWidget {
 public:
  struct Callbacks final {
    std::function<bool()> begin_sampling;
    std::function<void(core::Color)> preview;
    std::function<void()> commit;
    std::function<void()> cancel;
    std::function<void()> open_picker;
    // A canvas settings hit can replace the sampled pixel. No hit retains the
    // ordinary screen-color result; failure cancels the complete sample gesture.
    std::function<std::optional<bool>(QPoint)> sample_settings_at{};
  };

  AppearanceColorSampler(bool circular, Callbacks callbacks, QWidget* parent = nullptr);
  void setDefaultValue(core::Color value);
  [[nodiscard]] core::Color defaultValue() const noexcept;
  void editValue(core::Color value);

  void cancelSampling();
  void setStableSamplingSource(bool enabled) { eyedropper_.set_stable_source(enabled); }
  void setEffectInputSampling(EffectInputProvider effects) { eyedropper_.set_effect_input(std::move(effects)); }

  void setColor(core::Color value);
  [[nodiscard]] core::Color color() const noexcept;
  void setMixedColor(bool mixed);
  void setEntryState(bool exists, bool enabled);
  // A Mask badge in the swatch corner: Masks are aimed at this Fill or Stroke.
  void setMasked(bool masked) { if (masked_ != masked) { masked_ = masked; update(); } }
  // A gradient-mode entry shows its stops as a ramp (empty: solid color),
  // blended with the entry's authored color interpolation.
  void setGradient(std::vector<core::GradientStop> stops,
                   core::BlendColorSpace interpolation = core::BlendColorSpace::oklch,
                   bool longest_hue_route = false);
  void paintControl(QPainter& painter, bool engaged = false);

 protected:
  void paintEvent(QPaintEvent*) override;
  void focusInEvent(QFocusEvent* event) override;
  void focusOutEvent(QFocusEvent* event) override;

  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void keyPressEvent(QKeyEvent* event) override;

 private:
  void update_accessibility();
  void apply_sample(core::Color sampled);

  bool circular_{};
  bool keyboard_focus_{};
  Callbacks callbacks_;
  core::Color color_{76, 141, 255, 255};
  bool exists_{true};
  bool entry_enabled_{true};
  bool masked_{};
  core::Color default_color_{76, 141, 255, 255};
  bool mixed_color_{};
  std::vector<core::GradientStop> stops_;
  core::BlendColorSpace interpolation_{core::BlendColorSpace::oklch};
  bool longest_hue_route_{};
  SwatchEyedropperGesture<Callbacks> eyedropper_{
      *this, callbacks_, [this](core::Color sampled) { apply_sample(sampled); }};
};

class AppearanceSettingsButton final : public QAbstractButton {
 public:
  using StartDrag = std::function<void(QWidget&)>;

  explicit AppearanceSettingsButton(QString role, StartDrag start_drag,
                                    QWidget* parent = nullptr, bool chevron = true);
  void setColor(core::Color color);
  void setMixedColor(bool mixed);
  void setEntryState(bool exists, bool enabled);
  // SWATCH-001: the linked swatch name replaces the hex value.
  void setSwatchName(QString name);
  // A gradient-mode entry: the gradient type replaces the hex value (empty: solid).
  void setGradientLabel(QString label);

 protected:
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void paintEvent(QPaintEvent*) override;

 private:
  void update_text();
  QString role_;
  StartDrag start_drag_;
  core::Color color_{76, 141, 255, 255};
  QPoint drag_start_;
  bool exists_{true};
  bool entry_enabled_{true};
  bool mixed_color_{};
  bool drag_armed_{};
  bool drag_consumed_{};
  QString swatch_name_;
  QString gradient_label_;
  bool chevron_{true};
};

// How a Fill or Stroke swatch presents a gradient-mode entry: linked swatch
// stops at the current frame, else the entry's own stops, labelled with the
// gradient type. `gradient` is false for solid entries (and no entry).
struct AppearanceGradientDisplay final {
  bool gradient{};
  std::vector<core::GradientStop> stops;
  QString label;
  core::BlendColorSpace interpolation{core::BlendColorSpace::oklch};
  bool longest_hue_route{};
};
[[nodiscard]] AppearanceGradientDisplay appearance_gradient_display(
    const core::EditorServices& editor, const core::Uuid& owner, const core::AppearanceEntry* entry);

class AppearanceQuickControl final : public QWidget {
 public:
  struct Callbacks final {
    AppearanceColorSampler::Callbacks color;
    std::function<void(bool)> toggle_enabled;
    std::function<void()> open_settings;
    std::function<void(QWidget&)> start_settings_drag;
  };

  AppearanceQuickControl(QString role, bool circular_swatch, Callbacks callbacks,
                         QWidget* parent = nullptr);

  void setColor(core::Color color);
  [[nodiscard]] core::Color color() const noexcept;
  [[nodiscard]] QWidget& colorAnchor() noexcept;
  [[nodiscard]] core::Color defaultValue() const noexcept;
  [[nodiscard]] QWidget& enabledAnchor() noexcept;
  void setCompactText(bool compact);
  void setLeadingWidget(QWidget* widget);
  void setMixedColor(bool mixed);
  void setEntryState(bool exists, Qt::CheckState state);
  void setMasked(bool masked) { sampler_->setMasked(masked); }
  // SWATCH-001 chain badge; configure it with the control's color addresses.
  [[nodiscard]] SwatchLinkBadge& swatchLink() noexcept { return *link_; }
  // Shows the linked swatch's current-frame value, name and badge, or the
  // mixed-link state. Call after the ordinary value/mixed refresh.
  void refreshSwatchLink(const core::EditorServices& editor);
  // Gradient-mode entries show their ramp and gradient type (empty stops: solid).
  // Call after refreshSwatchLink; a linked gradient keeps the swatch name.
  void setGradient(std::vector<core::GradientStop> stops, QString label,
                   core::BlendColorSpace interpolation = core::BlendColorSpace::oklch,
                   bool longest_hue_route = false);
  // The primary entry's gradient display: linked swatch stops at the current
  // frame, else the entry's own stops, labelled with the gradient type. While
  // the entry is in gradient mode, clicking the swatch opens its settings
  // instead of the solid-color picker.
  void showGradient(const core::EditorServices& editor, const core::Uuid& owner, const core::AppearanceEntry* entry);

 protected:
  void resizeEvent(QResizeEvent* event) override;
  void paintEvent(QPaintEvent*) override;

 private:
  void syncSamplerTip();

  QString role_;
  Callbacks callbacks_;
  AppearanceToggle* toggle_{};
  QWidget* leading_{};
  AppearanceColorSampler* sampler_{};
  AppearanceSettingsButton* settings_{};
  SwatchLinkBadge* link_{};
  core::Color color_{76, 141, 255, 255};
  bool exists_{true};
  bool updating_{};
  bool compact_text_{};
  // The shown entry uses a gradient (or other non-solid) material.
  bool gradient_{};
  // The swatch tip outside gradient mode (color picking and sampling).
  QString color_tip_;
};

}  // namespace vecto::ui::windows
