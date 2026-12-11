#include "numeric_field.hpp"
#include "numeric_field_paint.hpp"
#include "system_cursor.hpp"
#include "tablet_input.hpp"
#include "windows/ui_theme.hpp"
#include "windows/ui_theme_palette.hpp"
#include <QtCore/QDebug>
#include <QtGui/QClipboard>
#include <QtWidgets/QGraphicsProxyWidget>
#include <QtWidgets/QGraphicsScene>
#include <QtWidgets/QGraphicsView>
#include <QtWidgets/QStyleOptionFrame>
#include <charconv>
#include <cmath>
#include <optional>

namespace vecto::ui {
namespace {
// Disabled chrome: Dark keeps its tuned colors; other palettes dim the enabled color (60% by default)
// toward the theme's field surface (read at paint time, so live theme switches follow).
QColor disabled_color(const QWidget& widget, const QColor& dark, const QColor& canonical, float amount = .6f) {
  return numeric_disabled_color(widget, dark, canonical, amount);
}

// A value stored as a float (Material settings, many document numbers) reaches the field
// widened to double: 0.1f is 0.10000000149011612. Typing text shows the float's own shortest
// form ("0.1") so the user does not edit float noise; other doubles stay unchanged.
double float_shortest(double number) {
  const float narrow = float(number);
  if (!std::isfinite(narrow) || double(narrow) != number) return number;
  char buffer[32];
  const auto written = std::to_chars(buffer, buffer + sizeof(buffer), narrow);
  if (written.ec != std::errc{}) return number;
  double shortest = number;
  const auto read = std::from_chars(buffer, written.ptr, shortest);
  return read.ec == std::errc{} ? shortest : number;
}

// A whole-count field (0 decimals) takes a typed fraction and rounds it (Blades "6.4" -> 6)
// instead of refusing it; Qt's 0-decimal validator rejects any decimal point.
// `input` already has its '.' replaced by the locale's decimal point.
std::optional<double> rounded_whole_input(const QDoubleSpinBox& field, QString input) {
  input = input.trimmed();
  if (!field.prefix().isEmpty() && input.startsWith(field.prefix())) input.remove(0, field.prefix().size());
  if (!field.suffix().isEmpty() && input.endsWith(field.suffix())) input.chop(field.suffix().size());
  bool ok{};
  const double number = field.locale().toDouble(input.trimmed(), &ok);
  if (!ok || !std::isfinite(number)) return std::nullopt;
  return std::round(number);
}
}  // namespace

NumericLineEdit::NumericLineEdit(QWidget* parent)
  : QLineEdit(parent) {
  setAlignment(Qt::AlignRight | Qt::AlignVCenter);
}

void NumericLineEdit::setFieldLabel(QString label) {
  // Panels re-apply labels on every refresh; an unchanged one must not repaint.
  if (label_ == label) return;
  label_ = std::move(label);
  updateTextLayout();
  update();
}

void NumericLineEdit::setCompactLayout(bool compact) {
  if (compact_layout_ == compact) return;
  compact_layout_ = compact;
  updateTextLayout();
  update();
}

const QString& NumericLineEdit::fieldLabel() const noexcept { return label_; }

int NumericLineEdit::labelHitWidth() const { return labelFontMetrics().horizontalAdvance(label_) + 16; }
QRect NumericLineEdit::textContentsRect() const {
  QStyleOptionFrame option; initStyleOption(&option);
  return style()->subElementRect(QStyle::SE_LineEditContents, &option, this).marginsRemoved(textMargins()).adjusted(2, 0, -2, 0);
}

void NumericLineEdit::setTrailingWidget(QWidget* widget) {
  trailing_ = widget;
  if (widget) widget->setParent(parentWidget());
  updateTextLayout();
}

QWidget* NumericLineEdit::trailingWidget() const { return trailing_; }

void NumericLineEdit::setAuxiliaryWidget(QWidget* widget) {
  auxiliary_ = widget;
  if (widget) widget->setParent(parentWidget());
  updateTextLayout();
}

QWidget* NumericLineEdit::auxiliaryWidget() const { return auxiliary_; }

QWidget* NumericLineEdit::leadingTrailingWidget() const { return auxiliary_ ? auxiliary_.data() : trailing_.data(); }

int NumericLineEdit::trailingWidth() const { return (int(bool(trailing_)) + int(bool(auxiliary_))) * parentWidget()->height(); }

bool NumericLineEdit::trailingContains(QPoint global) const {
  return trailingContainsLocal(parentWidget()->mapFromGlobal(global));
}

bool NumericLineEdit::trailingContainsLocal(QPoint field_local) const {
  return (trailing_ && trailing_->geometry().contains(field_local)) ||
      (auxiliary_ && auxiliary_->geometry().contains(field_local));
}

void NumericLineEdit::paintEvent(QPaintEvent* event) {
  QLineEdit::paintEvent(event);
  if (label_.isEmpty()) return;
  QPainter painter(this);
  paint_numeric_label(painter, *this, rect(), label_, isEnabled(), compact_layout_);
}

void NumericLineEdit::resizeEvent(QResizeEvent* event) {
  QLineEdit::resizeEvent(event);
  updateTextLayout();
}

void NumericLineEdit::changeEvent(QEvent* event) {
  QLineEdit::changeEvent(event);
  if (event->type() == QEvent::FontChange) updateTextLayout();
}

QFont NumericLineEdit::labelFont() const {
  return numeric_label_font(font());
}

QFontMetrics NumericLineEdit::labelFontMetrics() const { return QFontMetrics(labelFont()); }

void NumericLineEdit::updateTextLayout() {
  const auto* field = parentWidget();
  const int slot = field->height();
  if (trailing_) {
    trailing_->setGeometry(field->width() - slot, 0, slot, field->height());
    trailing_->raise();
  }
  if (auxiliary_) {
    auxiliary_->setGeometry(field->width() - trailingWidth(), 0, slot, field->height());
    auxiliary_->raise();
  }
  const int label_extent = label_.isEmpty() ? 0 : labelHitWidth();
  const auto* leading = leadingTrailingWidget();
  const int right = leading ? std::max(4, width() - mapFromParent(leading->pos()).x() + 4) : 4;
  const int left = std::min(std::max(0, width() - 34 - right), label_extent);
  const int top = compact_layout_ ? 0 : 6, bottom = compact_layout_ ? 0 : 12;
  setTextMargins(left, top, right, bottom);
}

ScrubbableDoubleSpinBox::ScrubbableDoubleSpinBox(QWidget* parent)
  : QDoubleSpinBox(parent),
      scrub_updates_(this, [this](QPointF position) {
        if (!scrubbing_) return;
        applyScrub(position, scrub_modifiers_);
      }) {
  numeric_editor_ = new NumericLineEdit(this);
  setLineEdit(numeric_editor_);
  setButtonSymbols(QAbstractSpinBox::NoButtons);
  setMinimumHeight(34);
  setKeyboardTracking(true);
  setAccelerated(false);
  setProperty("scrubbableNumeric", true);
  setCursor(system_cursor(Qt::SizeHorCursor));
  setMouseTracking(true);
  lineEdit()->setReadOnly(true);
  lineEdit()->setCursor(system_cursor(Qt::SizeHorCursor));
  lineEdit()->setMouseTracking(true);
  installEventFilter(this);
  lineEdit()->installEventFilter(this);
  connect(this, &QDoubleSpinBox::editingFinished, this,
          [this] { deactivateTyping(); });
}

void ScrubbableDoubleSpinBox::setFieldLabel(QString label) {
  numeric_editor_->setFieldLabel(std::move(label));
  updateGeometry();
}

QString ScrubbableDoubleSpinBox::fieldLabel() const { return numeric_editor_->fieldLabel(); }

void ScrubbableDoubleSpinBox::setCompactLayout(bool compact) { numeric_editor_->setCompactLayout(compact); }

void ScrubbableDoubleSpinBox::setAuxiliaryTrailingWidget(QWidget* widget) {
  if (numeric_editor_->auxiliaryWidget() == widget) return;
  if (auto* previous = numeric_editor_->auxiliaryWidget()) previous->removeEventFilter(this);
  numeric_editor_->setAuxiliaryWidget(widget);
  if (widget) widget->installEventFilter(this);
  updateGeometry(); update();
}

void ScrubbableDoubleSpinBox::setTrailingWidget(QWidget* widget) {
  // Sampled field bindings refresh every frame; retaining the same trailing
  // control must not invalidate the layout and graph-card paint cache.
  if (numeric_editor_->trailingWidget() == widget) return;
  if (auto* previous = numeric_editor_->trailingWidget()) previous->removeEventFilter(this);
  numeric_editor_->setTrailingWidget(widget);
  if (widget) widget->installEventFilter(this);
  updateGeometry(); update();
}

QSize ScrubbableDoubleSpinBox::minimumSizeHint() const {
  auto size = QDoubleSpinBox::minimumSizeHint();
  if (scrub_range_) size.setWidth(std::max(fontMetrics().horizontalAdvance(textFromValue(scrubMinimum())),
      fontMetrics().horizontalAdvance(textFromValue(scrubMaximum()))) + 24);
  // A field whose text must stay readable in full (a solved, read-only value) asks for more than the usual text area.
  const int text_area = std::max(64, property("minimumTextArea").toInt());
  size.setWidth(std::max(size.width(), numeric_editor_->labelHitWidth() + text_area + numeric_editor_->trailingWidth()));
  size.setHeight(std::max(size.height(), 34));
  return size;
}

QSize ScrubbableDoubleSpinBox::sizeHint() const { return scrub_range_ ? minimumSizeHint() : QDoubleSpinBox::sizeHint(); }

void ScrubbableDoubleSpinBox::setPrefix(const QString& prefix) { setFieldLabel(prefix.trimmed()); }

void ScrubbableDoubleSpinBox::setDecimals(int precision) {
  display_decimals_ = std::max(0, precision);
  // Zero decimals marks an integer field: Qt then rounds every value it holds,
  // so scrubbing, stepping and typing never show or emit a fraction. Other
  // fields keep extra internal precision for fine scrubbing.
  QDoubleSpinBox::setDecimals(display_decimals_ == 0 ? 0 : std::max(display_decimals_, 10));
}

int ScrubbableDoubleSpinBox::displayDecimals() const noexcept { return display_decimals_; }

void ScrubbableDoubleSpinBox::setLengthUnit(std::optional<core::LengthUnit> unit, double pixels_per_value) {
  if (!std::isfinite(pixels_per_value) || pixels_per_value <= 0) return;
  if (length_unit_ == unit && pixels_per_value_ == pixels_per_value) return;
  const QSignalBlocker block(this), text_block(lineEdit());
  length_unit_ = unit;
  pixels_per_value_ = pixels_per_value;
  if (!property("vectoMixed").toBool()) lineEdit()->setText(textFromValue(value()) + suffix());
  update();
}

std::optional<core::LengthUnit> ScrubbableDoubleSpinBox::lengthUnit() const { return length_unit_; }

void ScrubbableDoubleSpinBox::setDefaultValue(double value) noexcept { default_value_ = value; }

double ScrubbableDoubleSpinBox::defaultValue() const noexcept { return default_value_; }

void ScrubbableDoubleSpinBox::setScrubStep(double step) noexcept {
  scrub_step_ = step > 0.0 && std::isfinite(step) ? step : 0.0;
}

double ScrubbableDoubleSpinBox::scrubStep() const noexcept {
  if (const auto unified = unifiedStep()) return *unified;
  if (scrub_step_ > 0.0) return scrub_step_;
  const double arrow_step = std::abs(singleStep());
  if (arrow_step > 0.0 && std::isfinite(arrow_step)) return arrow_step;
  return 1.0;
}

bool ScrubbableDoubleSpinBox::percentField() const {
  return suffix().contains(QLatin1Char('%'));
}

bool ScrubbableDoubleSpinBox::normalizedField() const {
  return !length_unit_ && !text_format_ && suffix().trimmed().isEmpty() && display_decimals_ > 0
      && minimum() >= -1.0 && maximum() <= 1.0 && maximum() > minimum();
}

std::optional<double> ScrubbableDoubleSpinBox::unifiedStep() const {
  // Percent fields and normalized 0-1 fields share one stepping policy, so a
  // percentage moves one point per step and a fraction moves one hundredth.
  if (normalizedField()) return .01;
  if (!percentField()) return std::nullopt;
  const double span = maximum() - minimum();
  if (!std::isfinite(span) || span <= 0.0) return std::nullopt;
  if (span >= 10.0 || display_decimals_ == 0) return 1.0;
  if (span >= 1.0 || display_decimals_ == 1) return .1;
  return .01;
}

void ScrubbableDoubleSpinBox::setScrubModifierSteps(double fine, double coarse) noexcept {
  if (fine > 0 && std::isfinite(fine)) fine_scrub_factor_ = fine / scrubStep();
  if (coarse > 0 && std::isfinite(coarse)) coarse_scrub_factor_ = coarse / scrubStep();
}

void ScrubbableDoubleSpinBox::setScrubSnapsToStep(bool enabled) noexcept { scrub_snaps_to_step_ = enabled; }

void ScrubbableDoubleSpinBox::setRangeIndicatorVisible(bool visible) {
  range_indicator_visible_ = visible;
  update();
}

bool ScrubbableDoubleSpinBox::rangeIndicatorVisible() const noexcept {
return range_indicator_visible_;
}

void ScrubbableDoubleSpinBox::setScrubRange(double low, double high) {
  if (!std::isfinite(low) || !std::isfinite(high)) return;
  scrub_range_ = std::pair{std::min(low, high), std::max(low, high)};
  updateGeometry(); update();
}
double ScrubbableDoubleSpinBox::scrubMinimum() const noexcept { return scrub_range_ ? scrub_range_->first : minimum(); }
double ScrubbableDoubleSpinBox::scrubMaximum() const noexcept { return scrub_range_ ? scrub_range_->second : maximum(); }

void ScrubbableDoubleSpinBox::setAbsoluteRangeScrub(bool enabled) noexcept {
  absolute_range_scrub_ = enabled;
}

void ScrubbableDoubleSpinBox::setAnimationKeyCallback(std::function<void()> callback) {
  animation_key_requested_=std::move(callback);
  setProperty("animationNumericGesture",bool(animation_key_requested_));
}

void ScrubbableDoubleSpinBox::setEditingCanceledCallback(std::function<void()> callback) {
  editing_canceled_ = std::move(callback);
}

void ScrubbableDoubleSpinBox::setStepFinishedCallback(std::function<void()> callback) { step_finished_ = std::move(callback); }

void ScrubbableDoubleSpinBox::setResetCallback(std::function<void()> callback) { reset_requested_ = std::move(callback); }

void ScrubbableDoubleSpinBox::addScrubSurface(QWidget* surface) {
  if (!surface) return;
  TabletInput::enable_mouse_capture(*surface);
  scrub_surfaces_.push_back(surface);
  surface->setCursor(system_cursor(Qt::SizeHorCursor));
  surface->setMouseTracking(true);
  surface->installEventFilter(this);
}

void ScrubbableDoubleSpinBox::resetToDefault() {
  stopScrub(false);
  setFocus(Qt::MouseFocusReason);
  if (reset_requested_) {
    deactivateTyping(); auto reset = reset_requested_; reset(); return;
  }
  const bool mixed = property("vectoMixed").toBool();
  setProperty("vectoMixed", false);
  setSpecialValueText({});
  const double previous = value();
  setValue(default_value_);
  if (mixed && value() == previous) Q_EMIT valueChanged(value());
  deactivateTyping();
  Q_EMIT editingFinished();
}

bool ScrubbableDoubleSpinBox::cancelEditing() {
  stopScrub(false);
  deactivateTyping();
  if (!editing_canceled_) return false;
  editing_canceled_();
  return true;
}

bool ScrubbableDoubleSpinBox::typingActive() const noexcept { return typing_active_; }

double ScrubbableDoubleSpinBox::directionalScrubDistance(QPointF delta) noexcept {
constexpr double inverse_sqrt_two = 0.7071067811865475244;
return (delta.x() - delta.y()) * inverse_sqrt_two;
}

double ScrubbableDoubleSpinBox::linearScrubValue(
double initial, double projected_pixels, Qt::KeyboardModifiers modifiers,
double configured_step, double fine_factor, double coarse_factor) noexcept {
// Ordinary dragging is intentionally independent of the starting value. A
// field at zero must move just as readily as the same field at 10 or 1000.
// One configured step per projected pixel keeps direct manipulation
// responsive; Shift/Alt remain the coarse/fine controls.
constexpr double pixels_per_step = 1.0;
const double normal_step = configured_step > 0.0 && std::isfinite(configured_step)
? configured_step : 1.0;
double active_step = normal_step;
if (modifiers.testFlag(Qt::ShiftModifier)) active_step *= coarse_factor;
if (modifiers.testFlag(Qt::AltModifier)) active_step *= fine_factor;

double value = initial + projected_pixels * active_step / pixels_per_step;
if (modifiers.testFlag(Qt::ControlModifier)) {
value = std::round(value / active_step) * active_step;
}
return value;
}

void ScrubbableDoubleSpinBox::typingPresentationChanged() {}

double ScrubbableDoubleSpinBox::valueFromText(const QString& text) const {
  auto input = text.trimmed();
  // History interprets active fields before navigation. Re-reading an unchanged
  // rounded display must not create a new edit that immediately undoes itself.
  const auto display = textFromValue(value());
  if (input == display || input == (prefix() + display + suffix()).trimmed()) return value();
  if (text_parse_) return text_parse_(input).value_or(value());
  // As in validate(): '.' is the decimal point even where the locale's is ','.
  if (const auto decimal = locale().decimalPoint(); decimal != QStringLiteral(".")) {
    input.replace(QLatin1Char('.'), decimal);
  }
  if (!length_unit_) {
    if (display_decimals_ == 0)
      if (const auto whole = rounded_whole_input(*this, input)) return std::clamp(*whole, minimum(), maximum());
    return QDoubleSpinBox::valueFromText(input);
  }
  const auto unit = inputUnit(input);
  bool ok{};
  const double number = locale().toDouble(input, &ok);
  return ok ? core::length_to_pixels(number, unit) / pixels_per_value_ : value();
}

QValidator::State ScrubbableDoubleSpinBox::validate(QString& text, int& pos) const {
  if (text_parse_) return text_parse_(text.trimmed()) ? QValidator::Acceptable : QValidator::Intermediate;
  // A typed '.' is the decimal point in every locale. Where the locale's decimal is ','
  // (German and others) '.' would otherwise count as a thousands separator, so "3.25"
  // silently became 325; nobody types thousands separators into a scrub field.
  if (const auto decimal = locale().decimalPoint(); decimal != QStringLiteral(".")) {
    text.replace(QLatin1Char('.'), decimal);
  }
  if (!length_unit_) {
    if (display_decimals_ == 0) {
      if (const auto whole = rounded_whole_input(*this, text))
        return *whole >= minimum() && *whole <= maximum() ? QValidator::Acceptable : QValidator::Intermediate;
      // A decimal point typed on the way to a fraction ("6,") waits for its digits.
      if (text.trimmed().endsWith(locale().decimalPoint())) return QValidator::Intermediate;
    }
    return QDoubleSpinBox::validate(text, pos);
  }
  auto input = text.trimmed();
  const auto unit = inputUnit(input);
  QDoubleValidator validator;
  validator.setLocale(locale());
  validator.setNotation(QDoubleValidator::ScientificNotation);
  int cursor = std::min(pos, int(input.size()));
  const auto state = validator.validate(input, cursor);
  if (state == QValidator::Invalid && !input.isEmpty() &&
      QStringLiteral("pmci").contains(input.back().toLower())) {
    input.chop(1); input = input.trimmed();
    bool ok{}; (void)locale().toDouble(input, &ok);
    if (ok) return QValidator::Intermediate;
  }
  if (state != QValidator::Acceptable) return state;
  bool ok{};
  const auto number = core::length_to_pixels(locale().toDouble(input, &ok), unit) / pixels_per_value_;
  return ok && std::isfinite(number) && number >= minimum() && number <= maximum()
      ? QValidator::Acceptable : QValidator::Intermediate;
}

void ScrubbableDoubleSpinBox::stepBy(int steps) {
  if (const auto unified = unifiedStep(); unified && !length_unit_) {
    const double configured = singleStep();
    setSingleStep(*unified);
    QDoubleSpinBox::stepBy(steps);
    setSingleStep(configured);
  } else if (!length_unit_ && display_decimals_ == 0) {
    // A fractional arrow step would round back onto the same whole number.
    const double configured = singleStep();
    setSingleStep(std::max(1.0, std::round(std::abs(configured))));
    QDoubleSpinBox::stepBy(steps);
    setSingleStep(configured);
  } else if (!length_unit_) {
    QDoubleSpinBox::stepBy(steps);
  } else setValue(std::clamp(value() + steps * singleStep() * core::pixels_per_unit(*length_unit_) / pixels_per_value_,
                          minimum(), maximum()));
  auto finished = step_finished_; if (finished) finished();
}

QString ScrubbableDoubleSpinBox::textFromValue(double number) const {
  if (text_format_) return text_format_(number);
  return formattedValue(number, typing_active_);
}

void ScrubbableDoubleSpinBox::refreshText() { lineEdit()->setText(textFromValue(value())); }

void ScrubbableDoubleSpinBox::setTextFormat(std::function<QString(double)> format,
                                            std::function<std::optional<double>(const QString&)> parse) {
  text_format_ = std::move(format);
  text_parse_ = std::move(parse);
  // Typed timecodes contain ':' which the number validator would refuse.
  setCorrectionMode(QAbstractSpinBox::CorrectToPreviousValue);
  lineEdit()->setText(textFromValue(value()));
}

QString ScrubbableDoubleSpinBox::formattedValue(double number, bool full_precision) const {
  if (length_unit_) number = core::length_from_pixels(number * pixels_per_value_, *length_unit_);
  // No thousands separators: input reads '.' as the decimal point in every locale,
  // so a displayed "1.937" (1937 where the separator is '.') would re-read as 1.937.
  auto locale = this->locale();
  locale.setNumberOptions(locale.numberOptions() | QLocale::OmitGroupSeparator);
  QString text;
  if (full_precision) {
    text = locale.toString(float_shortest(number), 'g', QLocale::FloatingPointShortest);
  } else {
    const double magnitude = std::abs(number);
    const int precision = magnitude >= 10.0 ? 1 : magnitude >= 1.0 ? 2 :
        magnitude > 0.0 ? std::clamp(2 - int(std::floor(std::log10(magnitude))), 2, 323) : 0;
    text = locale.toString(number, 'f', precision);
    const QString decimal = locale.decimalPoint();
    while (text.endsWith(QLatin1Char('0')) && text.contains(decimal)) text.chop(1);
    if (text.endsWith(decimal)) text.chop(decimal.size());
  }
  if (text == QStringLiteral("-0")) text = QStringLiteral("0");
  if (length_unit_) text += QStringLiteral(" ") +
      QString::fromLatin1(core::length_unit_symbol(*length_unit_).data());
  return text;
}

void ScrubbableDoubleSpinBox::paintEvent(QPaintEvent* event) {
  QDoubleSpinBox::paintEvent(event);
  if (!range_indicator_visible_ || width() < 18 || height() < 12) return;

  QPainter painter(this);
  paint_numeric_range(painter, *this, size(), rangeTrackRight(), value(), scrubMinimum(), scrubMaximum(),
      isEnabled(), property("vectoMixed").toBool(), hovered_);
}

bool ScrubbableDoubleSpinBox::eventFilter(QObject* watched, QEvent* event) {
  if (watched == numeric_editor_->trailingWidget() || watched == numeric_editor_->auxiliaryWidget()) {
    if (event->type() == QEvent::Enter) setHovered(false);
    else if (event->type() == QEvent::Leave)
      QTimer::singleShot(0, this, [this] { refreshHoverState(); });
    return false;
  }
  const bool editor_event = watched == lineEdit();
  const bool field_event = watched == this;
  const bool added_surface = std::ranges::find(scrub_surfaces_, watched) !=
      scrub_surfaces_.end();
  if (!editor_event && !field_event && !added_surface)
    return QDoubleSpinBox::eventFilter(watched, event);

  // Filters run before QWidget rejects input on disabled children. Do not
  // scrub/reset/type here; leave the event to propagate to its enabled parent.
  if (!isEnabled()) {
    if (scrub_candidate_) stopScrub(false);
    return false;
  }

  // A field locked to an Instance's master (linkLocked) shows no hover, and its label
  // surfaces show the forbidden cursor and start no scrub.
  const bool locked = property("linkLocked").toBool();
  if (field_event && event->type() == QEvent::DynamicPropertyChange &&
      static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName() == "linkLocked") {
    for (auto* surface : scrub_surfaces_)
      surface->setCursor(system_cursor(locked ? Qt::ForbiddenCursor : Qt::SizeHorCursor));
    refreshHoverState();
  }
  if (locked && added_surface && (event->type() == QEvent::MouseButtonPress ||
      event->type() == QEvent::MouseButtonDblClick) &&
      static_cast<QMouseEvent*>(event)->button() != Qt::RightButton)
    return true;
  // QLineEdit extends its selection on any left-held move, even with its press refused.
  if (locked && event->type() == QEvent::MouseMove &&
      static_cast<QMouseEvent*>(event)->buttons().testFlag(Qt::LeftButton))
    return true;

  if (!scrub_candidate_ && (event->type() == QEvent::MouseButtonPress ||
      event->type() == QEvent::MouseButtonDblClick || event->type() == QEvent::MouseButtonRelease ||
      event->type() == QEvent::MouseMove)) {
    const auto* mouse = static_cast<QMouseEvent*>(event);
    const auto local = fieldPosition(*static_cast<QWidget*>(watched), *mouse);
    if (local ? numeric_editor_->trailingContainsLocal(local->toPoint())
              : numeric_editor_->trailingContains(mouse->globalPosition().toPoint())) {
      setHovered(false);
      return true;
    }
  }
  if (event->type() == QEvent::MouseButtonRelease && qobject_cast<QMenu*>(window())) {
    auto* mouse = static_cast<QMouseEvent*>(event);
    if (mouse->button() == Qt::RightButton) {
      // Qt's popup mouse route skips the context event for QWidgetAction
      // children. Use the same menu path as ordinary fields and keyboard input.
      const auto global = mouse->globalPosition().toPoint();
      QContextMenuEvent context(QContextMenuEvent::Mouse, mapFromGlobal(global), global);
      QApplication::sendEvent(this, &context);
      return true;
    }
  }
  if (event->type() == QEvent::ContextMenu) {
    auto* context = static_cast<QContextMenuEvent*>(event);
    QPointer<QMenu> menu = lineEdit()->createStandardContextMenu();
    if (!typing_active_ && !property("vectoMixed").toBool()) {
      for (auto* action : menu->actions()) if (action->objectName() == QStringLiteral("edit-copy")) {
        action->setEnabled(true);
        disconnect(action, nullptr, nullptr, nullptr);
        connect(action, &QAction::triggered, this, [this] {
          QApplication::clipboard()->setText(formattedValue(value(), true) + suffix());
        });
      }
    }
    menu->setObjectName("numericFieldContextMenu");
    // Keep field menus in the popup window layer, above embedded node cards.
    QWidget* menu_parent = this;
    if (auto* host = window()->graphicsProxyWidget(); host && host->scene() && !host->scene()->views().empty())
      menu_parent = host->scene()->views().front()->window();
    menu->setParent(menu_parent, menu->windowFlags() | Qt::BypassGraphicsProxyWidget);
    if (auto* proxy = menu->graphicsProxyWidget()) {
      proxy->setWidget(nullptr); // QLineEdit may have already embedded its menu.
      delete proxy;
    }
    menu->addSeparator();
    auto* reset = menu->addAction(QStringLiteral("Reset to Default"));
    reset->setObjectName(QStringLiteral("resetToDefault"));
    reset->setEnabled(isEnabled() && !isReadOnly() && !property("solvedField").toBool()); // a Solved Camera's result is read-only
    connect(reset, &QAction::triggered, this, [this] {
      run_field_menu_command(this, this, [this] { resetToDefault(); });
    });
    menu->exec(context->reason() == QContextMenuEvent::Keyboard
        ? mapToGlobal(rect().center()) : context->globalPos());
    delete menu.data();
    return true;
  }
  if (event->type() == QEvent::Enter || event->type() == QEvent::HoverEnter) {
    refreshHoverState();
  } else if (event->type() == QEvent::Leave || event->type() == QEvent::HoverLeave) {
    QTimer::singleShot(0, this, [this] { refreshHoverState(); });
  } else if (editor_event && event->type() == QEvent::FocusIn) {
    const auto reason = static_cast<QFocusEvent*>(event)->reason();
    if (!typing_active_ &&
        (reason == Qt::TabFocusReason || reason == Qt::BacktabFocusReason ||
         reason == Qt::ShortcutFocusReason))
      activateTyping();
  }

  if (scrub_candidate_ && (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease)) {
    const auto* key = static_cast<QKeyEvent*>(event);
    const auto modifier = key->key() == Qt::Key_Shift ? Qt::ShiftModifier :
        key->key() == Qt::Key_Alt ? Qt::AltModifier :
        key->key() == Qt::Key_Control ? Qt::ControlModifier : Qt::NoModifier;
    if (modifier != Qt::NoModifier) {
      auto modifiers = scrubModifiers(key->modifiers());
      modifiers.setFlag(modifier, event->type() == QEvent::KeyPress);
      if (scrubbing_) {
        scrub_updates_.discard();
        applyScrub(scrub_position_, modifiers);
      } else scrub_modifiers_ = modifiers;
      event->accept();
      return true;
    }
  }

  if (editor_event && event->type() == QEvent::MouseButtonDblClick) {
    auto* mouse = static_cast<QMouseEvent*>(event);
    const int label_width = numeric_editor_->labelHitWidth();
    if (mouse->button() == Qt::LeftButton && !fieldLabel().isEmpty() &&
        mouse->position().x() <= label_width) {
      if(animation_key_requested_ && mouse->modifiers()==Qt::AltModifier) return true;
      resetToDefault();
      return true;
    }
  } else if (event->type() == QEvent::MouseButtonPress) {
    auto* mouse = static_cast<QMouseEvent*>(event);
    if (mouse->button() == Qt::LeftButton) {
      scrub_updates_.begin_gesture();
      animation_click_=animation_key_requested_ && mouse->modifiers()==Qt::AltModifier &&
          (!editor_event || mouse->position().x()<=numeric_editor_->labelHitWidth());
      press_position_ = scrub_position_ = mouse->globalPosition();
      initial_value_ = property("vectoMixed").toBool() ? default_value_ : value();
      scrub_anchor_position_ = press_position_;
      scrub_anchor_value_ = initial_value_;
      scrub_modifiers_ = scrubModifiers(mouse->modifiers());
      // The range track's band is judged in field coordinates: in a zoomed-out node card a
      // global comparison put the whole field inside the band.
      const auto local = fieldPosition(*static_cast<QWidget*>(watched), *mouse);
      if (absolute_range_scrub_ && (editor_event || field_event) && local && local->y() >= height() - 14) {
        deactivateTyping();
        scrub_candidate_ = true;
        scrubbing_ = true;
        absolute_scrubbing_ = true;
        animation_click_=false;
        absolute_press_local_x_ = local->x();
        absolute_press_global_x_ = mouse->globalPosition().x();
        screen_scale_ = screenScale();
        if (scrub_modifiers_ == Qt::NoModifier) {
          applyAbsoluteRange(mouse->globalPosition());
          scrub_anchor_value_ = value();
        }
        grabScrubMouse(*qobject_cast<QWidget*>(watched));
        return true;
      }
      press_was_typing_ = typing_active_ && editor_event;
      if (field_event || added_surface) deactivateTyping();
      scrub_candidate_ = true;
      scrubbing_ = false;
    }
  } else if (event->type() == QEvent::MouseMove) {
    auto* mouse = static_cast<QMouseEvent*>(event);
    if (!scrub_candidate_) {
      return QDoubleSpinBox::eventFilter(watched, event);
    } else if (!mouse->buttons().testFlag(Qt::LeftButton)) {
      stopScrub(false);
    } else {
      const QPointF delta = mouse->globalPosition() - press_position_;
      bool started_scrubbing = false;
      if (!scrubbing_ && delta.manhattanLength() >= QApplication::startDragDistance()) {
        scrubbing_ = true;
        started_scrubbing = true;
        animation_click_=false;
        grabScrubMouse(*qobject_cast<QWidget*>(watched));
      }
      if (scrubbing_) {
        updateScrub(mouse->globalPosition(), mouse->modifiers(), started_scrubbing);
        return true;
      }
    }
  } else if (event->type() == QEvent::MouseButtonRelease && scrub_candidate_) {
    auto* mouse = static_cast<QMouseEvent*>(event);
    if (mouse->button() == Qt::LeftButton) {
      if (scrubbing_) {
        updateScrub(mouse->globalPosition(), mouse->modifiers(), true);
        stopScrub(true);
        return true;
      }
      scrub_candidate_ = false;
      if(animation_click_ && mouse->modifiers()==Qt::AltModifier) {
        animation_click_=false; press_was_typing_=false;
        auto key=animation_key_requested_; if(key) key();
        return true;
      }
      if (!press_was_typing_) activateTypingSoon();
      press_was_typing_ = false;
    }
  } else if (event->type() == QEvent::KeyPress) {
    const auto* key_event = static_cast<QKeyEvent*>(event);
    const int key = key_event->key();
    if (!typing_active_ && key_event->matches(QKeySequence::Copy) && !property("vectoMixed").toBool()) {
      QApplication::clipboard()->setText(formattedValue(value(), true) + suffix());
      return true;
    }
    if (!typing_active_ && key == Qt::Key_F2) {
      activateTypingSoon();
      return true;
    }
    if (!typing_active_ && (editor_event || field_event) && key != Qt::Key_Escape &&  // Esc text "\x1b" never types
        !key_event->text().isEmpty() &&
        !key_event->modifiers().testFlag(Qt::ControlModifier) &&
        !key_event->modifiers().testFlag(Qt::AltModifier)) {
      activateTyping();
      if (field_event) {
        QKeyEvent forwarded(key_event->type(), key_event->key(),
                            key_event->modifiers(), key_event->text(),
                            key_event->isAutoRepeat(), key_event->count());
        QApplication::sendEvent(lineEdit(), &forwarded);
        return true;
      }
      // The editor consumes the same event, including the first digit.
      return QDoubleSpinBox::eventFilter(watched, event);
    }
    if (key == Qt::Key_Escape) {  // no owner transaction: restore the edit's start value once, else pass Esc on
      const bool editing = typing_active_ || scrubbing_;
      const double start = scrubbing_ ? initial_value_ : typing_value_;
      if (cancelEditing() || editing) { if (!editing_canceled_) setValue(start); return true; }
    }
  } else if (event->type() == QEvent::FocusOut) {
    // Publish pending typed text before a canvas or Object Manager press can
    // switch the inspector selection. QDoubleSpinBox will emit
    // editingFinished while processing the same focus transition, which
    // commits the gesture before the new selection starts its own edit.
    if (typing_active_) interpretText();
    stopScrub(false);
  }
  return QDoubleSpinBox::eventFilter(watched, event);
}

void ScrubbableDoubleSpinBox::setHovered(bool hovered) {
  if (hovered_ == hovered) return;
  hovered_ = hovered;
  update();
  numeric_editor_->update();
}

void ScrubbableDoubleSpinBox::refreshHoverState() {
  const auto contains_cursor = [](const QWidget* widget) {
    return widget && widget->rect().contains(widget->mapFromGlobal(vecto::ui::TabletInput::cursor_position()));
  };
  bool hovered = contains_cursor(this);
  for (const auto* surface : scrub_surfaces_) hovered |= contains_cursor(surface);
  setHovered(hovered && !property("linkLocked").toBool() &&
             !numeric_editor_->trailingContains(vecto::ui::TabletInput::cursor_position()));
}

Qt::KeyboardModifiers ScrubbableDoubleSpinBox::scrubModifiers(
Qt::KeyboardModifiers modifiers) noexcept {
return modifiers & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier);
}

void ScrubbableDoubleSpinBox::updateScrub(QPointF position, Qt::KeyboardModifiers modifiers, bool flush) {
  if (scrubModifiers(modifiers) != scrub_modifiers_) {
    // End the old sensitivity segment before changing modifiers. Pending
    // samples retain their old step; the first new movement uses the new one.
    scrub_updates_.discard();
    applyScrub(scrub_position_, modifiers);
  }
  scrub_position_ = position;
  if (flush) {
    // First feedback and the authoritative release value are synchronous.
    scrub_updates_.flush(position);
  } else {
    // valueChanged can evaluate and present a scene. Like canvas drags, keep
    // only the newest pointer while that work occupies the GUI thread.
    scrub_updates_.offer(position);
  }
}

void ScrubbableDoubleSpinBox::applyScrub(QPointF global_position, Qt::KeyboardModifiers modifiers) {
  // Right or up increases; left or down decreases. Diagonal motion combines
  // both components. Qt's positive Y points down.
  if (property("vectoMixed").toBool()) {
    setProperty("vectoMixed", false);
    setSpecialValueText({});
  }

  const auto active_modifiers = scrubModifiers(modifiers);
  const auto evaluate_segment = [this, global_position](Qt::KeyboardModifiers segment_modifiers) {
    const double step = scrubStep() * (length_unit_ ? core::pixels_per_unit(*length_unit_) / pixels_per_value_ : 1.0);
    const auto delta = global_position - scrub_anchor_position_;
    const double projected = absolute_scrubbing_
        ? delta.x() / screen_scale_ * (maximum() - minimum()) / (std::max(1, rangeTrackRight() - 8) * step)
        : directionalScrubDistance(delta) * (percentField() || normalizedField() ? 0.1 : 1.0);
    if (scrub_snaps_to_step_ && !segment_modifiers.testFlag(Qt::AltModifier))
      segment_modifiers |= Qt::ControlModifier;
    const bool unified = unifiedStep().has_value();
    return linearScrubValue(scrub_anchor_value_, projected, segment_modifiers,
                            step,
                            unified ? .1 : fine_scrub_factor_,
                            unified ? 10.0 : coarse_scrub_factor_);
  };
  if (active_modifiers != scrub_modifiers_) {
    // Finish the old segment before changing decimal place so pressing or
    // releasing a modifier during a drag never reinterprets prior movement.
    scrub_anchor_value_ = std::clamp(
        evaluate_segment(scrub_modifiers_), minimum(), maximum());
    scrub_anchor_position_ = global_position;
    scrub_modifiers_ = active_modifiers;
    setValue(scrub_anchor_value_);
    return;
  }
  const double next = evaluate_segment(scrub_modifiers_);
  setValue(std::clamp(next, minimum(), maximum()));
}

int ScrubbableDoubleSpinBox::rangeTrackRight() const {
const auto* trailing = numeric_editor_->leadingTrailingWidget();
return trailing ? trailing->x() - 4 : width() - 8;
}

std::optional<QPointF> ScrubbableDoubleSpinBox::fieldPosition(const QWidget& watched, const QMouseEvent& mouse) const {
  if (&watched != this && !isAncestorOf(&watched)) return std::nullopt;
  return watched.mapTo(this, mouse.position());
}

void ScrubbableDoubleSpinBox::grabScrubMouse(QWidget& surface) {
  // A field in a node card already receives the whole drag: the press made its proxy the
  // scene's mouse grabber. Grabbing the embedded widget as well routes later moves to it
  // directly, with screen positions Qt derives wrongly once the Node Graph is zoomed, so a
  // scrub ran backwards and jumped on release.
  if (window()->graphicsProxyWidget()) return;
  surface.grabMouse();
}

double ScrubbableDoubleSpinBox::screenScale() const {
  const auto* proxy = window()->graphicsProxyWidget();
  const auto* scene = proxy ? proxy->scene() : nullptr;
  if (!scene || scene->views().isEmpty()) return 1.0;
  const auto* view = scene->views().front();
  const double scale = std::abs(proxy->deviceTransform(view->viewportTransform()).m11());
  return scale > 1e-6 ? scale : 1.0;
}

void ScrubbableDoubleSpinBox::applyAbsoluteRange(QPointF global_position) {
  constexpr int margin = 8;
  // The track is painted across the field, not its (possibly inset) editor.
  const double extent = std::max(1, rangeTrackRight() - margin);
  // From the press, not mapFromGlobal: Qt maps a zoomed node card's global points wrongly.
  const double local_x = absolute_press_local_x_ + (global_position.x() - absolute_press_global_x_) / screen_scale_;
  const double fraction = std::clamp((local_x - margin) / extent, 0.0, 1.0);
  setValue(std::lerp(scrubMinimum(), scrubMaximum(), fraction));
}

void ScrubbableDoubleSpinBox::stopScrub(bool finish_edit) {
  static const bool trace = qEnvironmentVariableIsSet("VECTO_TABLET_CAPTURE_TRACE");
  if (trace && (scrub_candidate_ || scrubbing_))
    qInfo() << "[numeric-scrub] stop" << this << "finish" << finish_edit << "scrubbing" << scrubbing_
            << "value" << value() << "grab" << QWidget::mouseGrabber();
  scrub_updates_.discard();
  animation_click_=false;
  if (scrubbing_ && QWidget::mouseGrabber()) QWidget::mouseGrabber()->releaseMouse();
  const bool was_scrubbing = scrubbing_;
  scrub_candidate_ = false;
  press_was_typing_ = false;
  scrubbing_ = false;
  absolute_scrubbing_ = false;
  if (finish_edit && was_scrubbing) Q_EMIT editingFinished();
}

void ScrubbableDoubleSpinBox::activateTyping() {
  const bool starting = !typing_active_;
  if (!typing_active_) typing_value_ = value();
  typing_active_ = true;
  if (starting && !property("vectoMixed").toBool()) lineEdit()->setText(textFromValue(value()) + suffix());
  typingPresentationChanged();
  lineEdit()->setReadOnly(false);
  lineEdit()->setCursor(system_cursor(Qt::IBeamCursor));
  lineEdit()->setFocus(Qt::MouseFocusReason);
  lineEdit()->selectAll();
}

void ScrubbableDoubleSpinBox::activateTypingSoon() {
  QTimer::singleShot(0, this, [this] { activateTyping(); });
}

void ScrubbableDoubleSpinBox::deactivateTyping() {
  typing_active_ = false;
  if (!property("vectoMixed").toBool()) lineEdit()->setText(textFromValue(value()) + suffix());
  typingPresentationChanged();
  lineEdit()->deselect();
  lineEdit()->setReadOnly(true);
  lineEdit()->setCursor(system_cursor(Qt::SizeHorCursor));
}

core::LengthUnit ScrubbableDoubleSpinBox::inputUnit(QString& text) const {
  for (auto unit : {core::LengthUnit::pixels, core::LengthUnit::millimeters,
                    core::LengthUnit::centimeters, core::LengthUnit::inches}) {
    const auto symbol = QString::fromLatin1(core::length_unit_symbol(unit).data());
    if (text.endsWith(symbol, Qt::CaseInsensitive)) {
      text.chop(symbol.size()); text = text.trimmed(); return unit;
    }
  }
  return length_unit_.value_or(core::LengthUnit::pixels);
}

NumericField::NumericField(QString label, double default_value, QWidget* parent)
  : QWidget(parent), editor_(new ScrubbableDoubleSpinBox(this)) {
  editor_->setDefaultValue(default_value);
  editor_->setFieldLabel(std::move(label));
  editor_->addScrubSurface(this);
  layout_ = new QHBoxLayout(this);
  layout_->setContentsMargins(0, 0, 0, 0);
  layout_->setSpacing(3);
  layout_->addWidget(editor_);
  setMinimumHeight(editor_->minimumHeight());
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  setFocusProxy(editor_);
}

ScrubbableDoubleSpinBox* NumericField::editor() const noexcept { return editor_; }

void NumericField::setLeadingWidget(QWidget* widget) {
  if (leading_ == widget) return;
  if (leading_) {
    layout_->removeWidget(leading_);
    leading_->deleteLater();
  }
  leading_ = widget;
  if (!leading_) return;
  leading_->setParent(this);
  layout_->insertWidget(0, leading_, 0, Qt::AlignVCenter);
}

}  // namespace vecto::ui
