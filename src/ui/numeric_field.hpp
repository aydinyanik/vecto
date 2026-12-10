#pragma once

#include "field_menu_command.hpp"
#include "windows/latest_pointer_frame_coalescer.hpp"
#include "vecto/core/length_unit.hpp"

#include <QtCore/QEvent>
#include <QtCore/QPointF>
#include <QtCore/QTimer>
#include <QtCore/QSignalBlocker>
#include <QtGui/QDoubleValidator>
#include <QtGui/QCursor>
#include <QtGui/QContextMenuEvent>
#include <QtWidgets/QMenu>
#include <QtWidgets/QGraphicsProxyWidget>
#include <QtWidgets/QGraphicsScene>
#include <QtWidgets/QGraphicsView>
#include <QtGui/QFocusEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPaintEvent>
#include <QtGui/QResizeEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QDoubleSpinBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QWidget>

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>
#include <vector>

namespace vecto::ui {

class NumericLineEdit final : public QLineEdit {
 public:
  explicit NumericLineEdit(QWidget* parent = nullptr);

  void setFieldLabel(QString label);

  void setCompactLayout(bool compact);

  [[nodiscard]] const QString& fieldLabel() const noexcept;
  [[nodiscard]] int labelHitWidth() const;
  [[nodiscard]] QRect textContentsRect() const;
  void setTrailingWidget(QWidget* widget);
  [[nodiscard]] QWidget* trailingWidget() const;
  // A second square slot left of the trailing widget (the Node FX indicator).
  void setAuxiliaryWidget(QWidget* widget);
  [[nodiscard]] QWidget* auxiliaryWidget() const;
  [[nodiscard]] QWidget* leadingTrailingWidget() const;
  [[nodiscard]] int trailingWidth() const;
  [[nodiscard]] bool trailingContains(QPoint global) const;
  // The same test for a point in the field's own coordinates (exact in a zoomed node card).
  [[nodiscard]] bool trailingContainsLocal(QPoint field_local) const;

 protected:
  void paintEvent(QPaintEvent* event) override;

  void resizeEvent(QResizeEvent* event) override;

  void changeEvent(QEvent* event) override;

 private:
  [[nodiscard]] QFont labelFont() const;

  [[nodiscard]] QFontMetrics labelFontMetrics() const;

  void updateTextLayout();

  QString label_;
  bool compact_layout_{};
  QPointer<QWidget> trailing_;
  QPointer<QWidget> auxiliary_;
};

// A compact numeric editor with relative directional scrubbing. It is a
// drop-in QDoubleSpinBox, so authoritative values and transactions remain owned
// by the caller rather than the widget.
class ScrubbableDoubleSpinBox : public QDoubleSpinBox {
  friend class NumericFieldPainter;
 public:
  explicit ScrubbableDoubleSpinBox(QWidget* parent = nullptr);

  void setFieldLabel(QString label);
  [[nodiscard]] QString fieldLabel() const;
  void setCompactLayout(bool compact);
  void setTrailingWidget(QWidget* widget);
  void setAuxiliaryTrailingWidget(QWidget* widget);
  QSize minimumSizeHint() const override;
  QSize sizeHint() const override;

  // Preserve the familiar spinbox call surface while presenting the prefix as
  // an independently styled field label rather than part of the numeric value.
  void setPrefix(const QString& prefix);

  // Keep extra internal precision so fine scrubbing can move below the normal
  // field step. Presentation remains compact and omits trailing zeroes.
  void setDecimals(int precision);
  [[nodiscard]] int displayDecimals() const noexcept;

  // value(), limits, defaults and emitted edits always remain canonical values.
  // This keeps every existing animation/transaction binding in canonical units.
  void setLengthUnit(std::optional<core::LengthUnit> unit, double pixels_per_value = 1.0);
  [[nodiscard]] std::optional<core::LengthUnit> lengthUnit() const;

  void setDefaultValue(double value) noexcept;
  [[nodiscard]] double defaultValue() const noexcept;

  // Scrub sensitivity is independent from keyboard/arrow stepping when a
  // field needs different interaction tuning. By default it follows singleStep.
  // Percent fields step by one point (0.1/0.01 for narrow ranges) and
  // normalized fractional fields within -1..1 step by 0.01, overriding both.
  void setScrubStep(double step) noexcept;
  [[nodiscard]] double scrubStep() const noexcept;
  void setScrubModifierSteps(double fine, double coarse) noexcept;
  // Quantize ordinary dragging to the active step; Alt keeps fine substeps.
  void setScrubSnapsToStep(bool enabled) noexcept;

  void setRangeIndicatorVisible(bool visible);
  [[nodiscard]] bool rangeIndicatorVisible() const noexcept;

  void setAbsoluteRangeScrub(bool enabled) noexcept;
  // Optional visual/absolute scrub range; typing and relative scrubbing keep the hard limits.
  void setScrubRange(double minimum, double maximum);
  [[nodiscard]] double scrubMinimum() const noexcept;
  [[nodiscard]] double scrubMaximum() const noexcept;

  void setAnimationKeyCallback(std::function<void()> callback);
  void setEditingCanceledCallback(std::function<void()> callback);
  // Wheel/arrow steps have no editingFinished signal; owners may finish them here.
  void setStepFinishedCallback(std::function<void()> callback);
  // Custom text such as a timecode: `format` shows a value, `parse` reads typed text back
  // (nothing for text it cannot read). Scrubbing and steps still work on the number.
  void setTextFormat(std::function<QString(double)> format, std::function<std::optional<double>(const QString&)> parse);
  // Shows the value again, after something the text format reads has changed.
  void refreshText();
  // Compound editors may select properties with distinct authored defaults.
  void setResetCallback(std::function<void()> callback);

  void addScrubSurface(QWidget* surface);

  void resetToDefault();

  // View hosts use the same cancellation path as Escape before reparenting or
  // destroying a live numeric surface. Always release any scrub pointer grab.
  bool cancelEditing();

  [[nodiscard]] bool typingActive() const noexcept;

  // Exposed for deterministic interaction tests and for non-widget gesture
  // adapters that need exactly the same modifier behavior.
  [[nodiscard]] static double directionalScrubDistance(QPointF delta) noexcept;

  [[nodiscard]] static double linearScrubValue(
      double initial, double projected_pixels, Qt::KeyboardModifiers modifiers,
      double configured_step, double fine_factor = .1, double coarse_factor = 10) noexcept;

 protected:
  virtual void typingPresentationChanged();
  double valueFromText(const QString& text) const override;
  QValidator::State validate(QString& text, int& pos) const override;
  void stepBy(int steps) override;
  QString textFromValue(double number) const override;

  void paintEvent(QPaintEvent* event) override;

  // Right end of the range track in field coordinates. Fields with their own
  // trailing chrome stop the track before it.
  [[nodiscard]] virtual int rangeTrackRight() const;

  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  [[nodiscard]] QString formattedValue(double number, bool full_precision) const;
  [[nodiscard]] bool percentField() const;
  [[nodiscard]] bool normalizedField() const;
  [[nodiscard]] std::optional<double> unifiedStep() const;
  void setHovered(bool hovered);

  void refreshHoverState();

  [[nodiscard]] static Qt::KeyboardModifiers scrubModifiers(
      Qt::KeyboardModifiers modifiers) noexcept;

  void updateScrub(QPointF position, Qt::KeyboardModifiers modifiers, bool flush);

  void applyScrub(QPointF global_position, Qt::KeyboardModifiers modifiers);

  void applyAbsoluteRange(QPointF global_position);

  void stopScrub(bool finish_edit);

  void activateTyping();

  void activateTypingSoon();

  void deactivateTyping();
  // A mouse event's point in this field's coordinates when `watched` is this field or one of its
  // children (Qt's own mapping of the event, exact in a zoomed node card); empty otherwise.
  [[nodiscard]] std::optional<QPointF> fieldPosition(const QWidget& watched, const QMouseEvent& mouse) const;
  // Grabs the mouse for a scrub, except in a node card, whose scene already holds the drag.
  void grabScrubMouse(QWidget& surface);
  // Screen pixels per field pixel: below 1 in a node card of a zoomed-out Node Graph.
  [[nodiscard]] double screenScale() const;

  QPointF press_position_;
  core::LengthUnit inputUnit(QString& text) const;
  std::optional<core::LengthUnit> length_unit_;
  std::function<QString(double)> text_format_;
  std::function<std::optional<double>(const QString&)> text_parse_;
  double pixels_per_value_{1.0};
  QPointF scrub_anchor_position_;
  QPointF scrub_position_;
  double initial_value_{};
  double typing_value_{};  // the value typing started from (Escape restores it)
  double scrub_anchor_value_{};
  double default_value_{};
  std::function<void()> reset_requested_;
  double scrub_step_{};
  double fine_scrub_factor_{.1}, coarse_scrub_factor_{10};
  int display_decimals_{2};
  bool scrub_candidate_{};
  bool press_was_typing_{};
  bool scrubbing_{};
  bool typing_active_{};
  bool hovered_{};
  bool range_indicator_visible_{true};
  bool absolute_range_scrub_{};
  std::optional<std::pair<double, double>> scrub_range_;
  bool absolute_scrubbing_{};
  // An absolute range scrub's press in field coordinates and on screen, and the field's
  // screen pixels per field pixel (a node card zoomed out in the Node Graph draws it smaller).
  double absolute_press_local_x_{};
  double absolute_press_global_x_{};
  double screen_scale_{1.0};
  Qt::KeyboardModifiers scrub_modifiers_{};
  bool scrub_snaps_to_step_{};
  std::function<void()> editing_canceled_;
  std::function<void()> step_finished_;
  std::function<void()> animation_key_requested_;
  bool animation_click_{};
  std::vector<QWidget*> scrub_surfaces_;
  NumericLineEdit* numeric_editor_{};
  windows::LatestPointerFrameCoalescer scrub_updates_;
};

// Integrated label + editor presentation used by Attributes panels. Consumers
// connect to editor()->valueChanged/editingFinished and own the transaction.
class NumericField final : public QWidget {
 public:
  NumericField(QString label, double default_value, QWidget* parent = nullptr);

  [[nodiscard]] ScrubbableDoubleSpinBox* editor() const noexcept;

  // Property-row accessories live in the left gutter before the field and its
  // embedded label; they are not painted into or owned by the input control.
  void setLeadingWidget(QWidget* widget);

 private:
  QHBoxLayout* layout_{};
  QWidget* leading_{};
  ScrubbableDoubleSpinBox* editor_{};
};

}  // namespace vecto::ui
