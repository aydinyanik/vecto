#pragma once
#include "async_color_sampling.hpp"
#include "../system_cursor.hpp"
#include "../tablet_input.hpp"
#include "screen_color_sampling.hpp"
#include "swatch_drop.hpp"
#include "vecto/core/color.hpp"
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>


#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <QtWidgets/QApplication>
#include <QtGui/QGuiApplication>
#include <QtCore/QLineF>
#include <QtCore/QPoint>
#include <QtCore/QPointF>
#include <QtCore/QTimer>
#include <QtWidgets/QWidget>

namespace vecto::ui::windows {

#ifndef _WIN32
class PortalColorPicker;
#endif

// Shared screen eyedropper: owns the screen capture, the 16 ms cursor sampling
// timer and the asynchronous readback gesture. `finish` drains the newest
// position; `release` cancels immediately and drops late results.
class ScreenEyedropper final {
 public:
  using Sampled = std::function<void(core::Color)>;

  ScreenEyedropper(QWidget& owner, Sampled sampled, bool ignore_owner_window = false);
  ScreenEyedropper(const ScreenEyedropper&) = delete;
  ScreenEyedropper& operator=(const ScreenEyedropper&) = delete;
  ~ScreenEyedropper();

  // Acquires the capture and starts cursor sampling once `accept` agrees.
  bool begin(const std::function<bool()>& accept = {});
  void sample();
  void finish(std::function<void(bool)> completed);
  // On restricted desktops, delegate selection to the system color-picker portal.
  // Returns false when direct screen sampling is available instead.
  bool pick_desktop(std::function<void(bool)> completed);
  void release();
  [[nodiscard]] bool finishing() const noexcept;
  // Keep canvas sampling independent of the live edits delivered after each read.
  // Opt-in: retain each available canvas image until completion or cancellation.
  void set_stable_source(bool enabled) noexcept { stable_source_ = enabled; }
  void set_effect_input(EffectInputProvider effects) { effect_input_ = std::move(effects); }
  // SWATCH-002: while paused (a rail flyout chip is resolved by identity) no
  // screen pixel is read and late pixel results are dropped.
  void set_paused(bool paused);
  [[nodiscard]] bool paused() const noexcept { return paused_; }

 private:
  QWidget& owner_;
  Sampled sampled_;
  bool ignore_owner_window_{};
  bool paused_{};
  bool stable_source_{};
  EffectInputProvider effect_input_;
  struct SnapshotSource { std::uint64_t identity{}, revision{}; };
  std::vector<SnapshotSource> snapshot_sources_;
  QTimer timer_;
  ColorSamplingGesture reads_;
  bool finishing_{};
  bool external_target_{};
  ScreenCaptureHandle capture_{};
#ifndef _WIN32
  std::unique_ptr<PortalColorPicker> portal_;
#endif
};

// Swatch press gesture: click (or Enter/Space) opens the picker, dragging past the
// start distance samples the screen, release commits, Escape cancels. `Callbacks`
// supplies begin_sampling/commit/cancel/open_picker and may add
// `sample_settings_at(QPoint) -> std::optional<bool>` to override the release result.
template <typename Callbacks>
class SwatchEyedropperGesture final {
 public:
  SwatchEyedropperGesture(QWidget& owner, const Callbacks& callbacks,
                          ScreenEyedropper::Sampled sampled)
      : owner_(owner), callbacks_(callbacks), eyedropper_(owner, std::move(sampled)) {
    // Keep a pen drag on its sampler while crossing native canvas/flyout surfaces.
    TabletInput::enable_mouse_capture(owner_);
  }
  ~SwatchEyedropperGesture() { stop(); }

  [[nodiscard]] bool pressed() const noexcept { return pressed_; }
  [[nodiscard]] bool sampling() const noexcept { return sampling_; }
  // True once this press delivered a preview; lets mixed values preview an unchanged sample.
  [[nodiscard]] bool previewed() const noexcept { return previewed_; }
  void mark_previewed() noexcept { previewed_ = true; }
  void set_stable_source(bool enabled) noexcept { eyedropper_.set_stable_source(enabled); }
  void set_effect_input(EffectInputProvider effects) { eyedropper_.set_effect_input(std::move(effects)); }

  bool press(QMouseEvent* event) {
    if (eyedropper_.finishing() || !owner_.isEnabled() || event->button() != Qt::LeftButton)
      return false;
    press_global_ = event->globalPosition(); pressed_ = true; previewed_ = false;
    owner_.setFocus(Qt::MouseFocusReason);
    owner_.grabMouse(system_cursor(Qt::CrossCursor)); owner_.grabKeyboard();
    event->accept();
    return true;
  }
  void move(QMouseEvent* event) {
    if (!pressed_ || eyedropper_.finishing()) return;
    if (!sampling_ && QLineF(press_global_, event->globalPosition()).length() >=
                          QApplication::startDragDistance()) {
      if (!eyedropper_.begin([this] { return callbacks_.begin_sampling && callbacks_.begin_sampling(); })) {
        stop(); return;
      }
      sampling_ = true;
    }
    if (sampling_) {
      // SWATCH-002: over the rail flyout, chips resolve by identity (no pixels).
      const auto chip = track_palette_sample(owner_, event->globalPosition().toPoint());
      eyedropper_.set_paused(chip.has_value());
      if (chip) preview_palette_chip(*chip);
      else { palette_hover_.clear(); eyedropper_.sample(); }
      // SWATCH-001: the chain badge shows only while a Ctrl+Alt link is available.
      const auto sample = chip ? std::nullopt
          : sampled_color_link(owner_, event->globalPosition().toPoint(), event->modifiers());
      const bool link = chip ? palette_chip_links(*chip, event->modifiers()) : sample && sample->source;
      if (link != link_cursor_) {
        link_cursor_ = link;
        QGuiApplication::changeOverrideCursor(link ? swatch_link_cursor() : system_cursor(Qt::CrossCursor));
      }
    }
    event->accept();
  }
  bool release(QMouseEvent* event) {
    if (!pressed_ || event->button() != Qt::LeftButton) return false;
    if (eyedropper_.finishing()) { event->accept(); return true; }
    if (sampling_) {
      const QPoint release_position = event->globalPosition().toPoint();
      // SWATCH-002: releasing on a rail flyout chip links a global chip, or copies
      // the chip's authored value (Alt copies, Ctrl+Alt links).
      if (const auto chip = track_palette_sample(owner_, release_position)) {
        QWidget& owner = owner_;
        const auto modifiers = event->modifiers();
        if (palette_chip_links(*chip, modifiers) || !chip->stops.empty()) {
          cancel();
          (void)apply_palette_swatch(owner, *chip, modifiers);
        } else {
          stop();
          if constexpr (requires(const Callbacks& c) { c.preview; }) {
            if (callbacks_.preview) callbacks_.preview(chip->color);
          }
          if (callbacks_.commit) callbacks_.commit();
        }
        end_palette_sample();
        event->accept();
        return true;
      }
      eyedropper_.set_paused(false);
      // Ctrl+Alt over a vector Fill/Stroke links both colors through a Global swatch
      // instead of copying its pixel; releasing over the Swatches panel creates a
      // swatch from this control.
      const bool panel = swatches_panel_drop_at(owner_, release_position);
      const auto link = panel ? std::nullopt : sampled_color_link(owner_, release_position, event->modifiers());
      if ((link && link->source) || panel) {
        QWidget& owner = owner_;
        cancel();
        if (link) (void)link_sampled_color(owner, *link->source);
        else (void)create_swatch_from_control(owner);
        event->accept();
        return true;
      }
      // Nothing linkable under the pointer: the sample copies its color and says why.
      if (link) warn_sampled_link(owner_, link->refusal);
      eyedropper_.sample();
      if (QWidget::mouseGrabber() == &owner_) owner_.releaseMouse();
      eyedropper_.finish([this, release_position](bool success) {
        stop();
        if constexpr (requires(const Callbacks& c) { c.sample_settings_at; }) {
          if (callbacks_.sample_settings_at)
            if (const auto settings = callbacks_.sample_settings_at(release_position)) success = *settings;
        }
        if (success) { if (callbacks_.commit) callbacks_.commit(); }
        else if (callbacks_.cancel) callbacks_.cancel();
      });
    } else {
      stop();
      if (callbacks_.open_picker) callbacks_.open_picker();
    }
    event->accept();
    return true;
  }
  bool key(QKeyEvent* event) {
    if (pressed_ && event->key() == Qt::Key_Escape) {
      cancel(); event->accept(); return true;
    }
    if (!pressed_ && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter ||
                      event->key() == Qt::Key_Space)) {
      if (callbacks_.open_picker) callbacks_.open_picker();
      event->accept(); return true;
    }
    return false;
  }
  void cancel() {
    const bool sampled = sampling_;
    stop(); // Also invalidates pending asynchronous sample completion.
    if (sampled && callbacks_.cancel) callbacks_.cancel();
  }

 private:
  void stop() {
    const bool sampled = sampling_;
    eyedropper_.release(); pressed_ = false; sampling_ = false; link_cursor_ = false; palette_hover_.clear();
    if (sampled) end_palette_sample();
  }
  // Hovered flyout chips preview their authored color like panel hover.
  void preview_palette_chip(const SwatchChip& chip) {
    const auto key = chip.source == SwatchChip::Source::swatch ? chip.id.text() : core::color_hex(chip.color);
    if (key == palette_hover_) return;
    palette_hover_ = key;
    if (!chip.stops.empty()) return;  // A gradient cannot preview on a color control.
    if constexpr (requires(const Callbacks& c) { c.preview; }) {
      if (callbacks_.preview) { callbacks_.preview(chip.color); previewed_ = true; }
    }
  }

  QWidget& owner_;
  const Callbacks& callbacks_;
  ScreenEyedropper eyedropper_;
  QPointF press_global_;
  bool pressed_{};
  bool sampling_{};
  bool previewed_{};
  bool link_cursor_{};
  std::string palette_hover_;
};

}  // namespace vecto::ui::windows
