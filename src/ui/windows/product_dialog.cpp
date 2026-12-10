#include "product_dialog.hpp"

#include "attribute_help.hpp"
#include "ui_icons.hpp"
#include "ui_theme.hpp"
#include "ui_theme_colors.hpp"
#include "ui_theme_palette.hpp"

#include <QtCore/QEvent>
#include <QtGui/QFontMetrics>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QProgressBar>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {

constexpr int kMessageWidth = 440;

// Resolved colors of the active interface theme. Surfaces s1-s4 are the
// theme's panel tones 1-4 (canonical grays at the tone stops), t1 is primary
// text, and t2/t3 blend it toward the dialog surface for secondary and
// tertiary text, so every theme keeps a three-step hierarchy.
struct DialogInk {
  QColor s1, s2, s3, s4, frame, t1, t2, t3, accent, on_accent, danger, on_danger, warning, error;
};

QColor blend(const QColor& from, const QColor& to, float amount) {
  return QColor::fromRgbF(from.redF() + (to.redF() - from.redF()) * amount,
                          from.greenF() + (to.greenF() - from.greenF()) * amount,
                          from.blueF() + (to.blueF() - from.blueF()) * amount);
}

DialogInk dialog_ink(const QWidget* widget) {
  const bool light = is_light_theme(effective_ui_theme(widget));
  DialogInk ink;
  ink.s1 = theme_color(QColor("#171717"), widget);
  ink.s2 = theme_color(QColor("#202020"), widget);
  ink.s3 = theme_color(QColor("#292929"), widget);
  ink.s4 = theme_color(QColor("#363636"), widget);
  ink.frame = light ? ink.s4 : ink.s3;
  ink.t1 = theme_color(QColor("#CCCCCC"), widget);
  ink.t2 = blend(ink.t1, ink.s2, .28f);
  ink.t3 = blend(ink.t1, ink.s2, .5f);
  ink.accent = theme_color(QColor("#D48643"), widget);
  // Dark ink on bright accents (the darkest tone, or primary text on light
  // themes); white on deep accents such as Light's rust.
  const auto dark_ink = light ? ink.t1 : theme_color(QColor("#000000"), widget);
  ink.on_accent = ink.accent.lightnessF() > .5f ? dark_ink : QColor(Qt::white);
  ink.danger = QColor(light ? "#D20F39" : "#E5604F");
  ink.on_danger = light ? QColor(Qt::white) : dark_ink;
  ink.warning = QColor(light ? "#B8620A" : "#E5A13A");
  ink.error = ink.danger;
  return ink;
}

// rgb() keeps resolved colors out of the theme adapter's canonical #hex mapping.
QString css(const QColor& color) {
  return QStringLiteral("rgb(%1,%2,%3)").arg(color.red()).arg(color.green()).arg(color.blue());
}

QString dialog_style(const QWidget* widget) {
  const auto ink = dialog_ink(widget);
  const auto hover_accent = blend(ink.accent, QColor(Qt::white), .12f);
  const auto pressed_accent = blend(ink.accent, QColor(Qt::black), .1f);
  const auto hover_danger = blend(ink.danger, QColor(Qt::white), .12f);
  const auto pressed_danger = blend(ink.danger, QColor(Qt::black), .1f);
  QString style = product_theme();
  style += QStringLiteral(
      "QDialog{background:transparent;border:0;}"
      // Body labels name their controls; they stay quieter than the values.
      "QLabel{background:transparent;color:%1;font-size:13px;font-weight:400;}"
      "QWidget#dialogTop,QWidget#dialogHeader{background:transparent;}"
      "QLabel#confirmationHeading{color:%2;font-size:14px;font-weight:600;}"
      "QLabel#confirmationMessage{color:%3;font-size:13px;font-style:italic;font-weight:400;}"
      "QLabel#dialogDetail{color:%3;background:%4;border:1px solid %5;border-radius:6px;padding:8px;}"
      "QToolButton#dialogClose{background:transparent;border:0;border-radius:6px;padding:0;}"
      "QToolButton#dialogClose:hover{background:%6;}"
      "QToolButton#dialogClose:pressed{background:%5;}")
      .arg(css(ink.t3), css(ink.t1), css(ink.t2), css(ink.s1), css(ink.s4), css(ink.s3));
  style += QStringLiteral(
      "QPushButton{min-height:28px;max-height:28px;padding:0 14px;border:1px solid %1;border-radius:6px;"
      "background:%2;color:%3;font-size:14px;font-weight:400;}"
      "QPushButton:hover{background:%1;}"
      "QPushButton:pressed{background:%4;}"
      "QPushButton:disabled{color:%5;}")
      .arg(css(ink.s4), css(ink.s3), css(ink.t1), css(ink.s2), css(ink.t3));
  style += QStringLiteral(
      "QPushButton[dialogRole=\"primary\"]{background:%1;border-color:%1;color:%2;font-weight:600;}"
      "QPushButton[dialogRole=\"primary\"]:hover{background:%3;border-color:%3;}"
      "QPushButton[dialogRole=\"primary\"]:pressed{background:%4;border-color:%4;}"
      // A disabled primary action looks like any disabled button, never clickable.
      "QPushButton[dialogRole=\"primary\"]:disabled{background:%5;border-color:%6;color:%7;}")
      .arg(css(ink.accent), css(ink.on_accent), css(hover_accent), css(pressed_accent),
           css(ink.s3), css(ink.s4), css(ink.t3));
  style += QStringLiteral(
      "QPushButton[dialogRole=\"destructive\"]{background:%1;border-color:%1;color:%2;font-weight:600;}"
      "QPushButton[dialogRole=\"destructive\"]:hover{background:%3;border-color:%3;}"
      "QPushButton[dialogRole=\"destructive\"]:pressed{background:%4;border-color:%4;}")
      .arg(css(ink.danger), css(ink.on_danger), css(hover_danger), css(pressed_danger));
  style += QStringLiteral(
      "QLineEdit,QComboBox{min-height:28px;max-height:28px;padding:0 10px;border:1px solid %1;border-radius:6px;"
      "background:%2;color:%3;font-size:14px;font-weight:400;}"
      "QCheckBox{color:%3;font-size:14px;font-weight:400;spacing:8px;}"
      "QProgressBar{border:1px solid %1;border-radius:5px;background:%2;color:%3;"
      "text-align:center;min-height:12px;max-height:12px;font-size:10px;}"
      "QProgressBar::chunk{background:%4;border-radius:4px;}")
      .arg(css(ink.s4), css(ink.s1), css(ink.t1), css(ink.accent));
  return style;
}

QColor button_ink(const DialogInk& ink, ProductDialog::ButtonRole role) {
  switch (role) {
    case ProductDialog::ButtonRole::primary: return ink.on_accent;
    case ProductDialog::ButtonRole::destructive: return ink.on_danger;
    case ProductDialog::ButtonRole::secondary: break;
  }
  return ink.t1;
}

bool shows_title_icon(DialogTone tone) {
  return tone == DialogTone::warning || tone == DialogTone::error;
}

QStringView tone_icon(DialogTone tone) {
  switch (tone) {
    case DialogTone::warning: return u"triangle-alert";
    case DialogTone::error: return u"circle-x";
    case DialogTone::question: return u"circle-question-mark";
    case DialogTone::info: break;
  }
  return u"info";
}

QByteArray ink_name(const QColor& color) { return color.name().toLatin1(); }

// Brightens the close icon while the pointer is over the button.
class CloseHover final : public QObject {
 public:
  using QObject::QObject;

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (event->type() == QEvent::Enter || event->type() == QEvent::Leave) {
      auto* button = static_cast<QToolButton*>(watched);
      const auto ink = dialog_ink(button);
      const auto& color = event->type() == QEvent::Enter ? ink.t1 : ink.t3;
      button->setIcon(QIcon(ui_icon_pixmap(u"x", button->iconSize(), ink_name(color),
                                           button->devicePixelRatioF())));
    }
    return QObject::eventFilter(watched, event);
  }
};

}  // namespace

ProductDialog::ProductDialog(QWidget* parent, const QString& heading, const QString& message,
                             DialogTone tone, QStringView icon)
    : QDialog(parent), title_icon_name_(icon.isEmpty() ? tone_icon(tone).toString() : icon.toString()),
      tone_(tone) {
  setObjectName(QStringLiteral("productDialog"));
  setWindowTitle(heading);
  setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
  setAttribute(Qt::WA_TranslucentBackground);
  setModal(true);
  setPalette(product_palette());
  // Segmented choices inside dialogs use the accent-filled face (segmented_checkbox.cpp).
  setProperty("_vectoAccentSegments", true);

  auto* layout = new QVBoxLayout(this);
  layout->setSizeConstraint(QLayout::SetFixedSize);
  layout->setContentsMargins(1, 1, 1, 1);
  layout->setSpacing(0);

  // Title bar and description strip; paintEvent fills them as one band.
  top_ = new QWidget(this);
  top_->setObjectName(QStringLiteral("dialogTop"));
  auto* top = new QVBoxLayout(top_);
  top->setContentsMargins(0, 0, 0, 0);
  top->setSpacing(0);

  header_ = new QWidget(top_);
  header_->setObjectName(QStringLiteral("dialogHeader"));
  auto* header = new QHBoxLayout(header_);
  header->setContentsMargins(20, 11, 12, 11);
  header->setSpacing(8);
  title_icon_ = new QLabel(header_);
  title_icon_->setObjectName(QStringLiteral("dialogTitleIcon"));
  title_icon_->setFixedSize(16, 16);
  title_icon_->setVisible(shows_title_icon(tone_));
  header->addWidget(title_icon_);
  auto* title = new QLabel(heading, header_);
  title->setObjectName(QStringLiteral("confirmationHeading"));
  title->setTextFormat(Qt::PlainText);
  header->addWidget(title, 1);
  close_ = new QToolButton(header_);
  close_->setObjectName(QStringLiteral("dialogClose"));
  close_->setAccessibleName(QStringLiteral("Close"));
  close_->setFixedSize(26, 26);
  close_->setIconSize({16, 16});
  close_->setFocusPolicy(Qt::NoFocus);
  close_->installEventFilter(new CloseHover(close_));
  bind_attribute_help(close_, QStringLiteral("DialogClose"));
  connect(close_, &QToolButton::clicked, this, &QDialog::reject);
  header->addWidget(close_);
  top->addWidget(header_);

  message_ = new QLabel(message, top_);
  message_->setObjectName(QStringLiteral("confirmationMessage"));
  message_->setTextFormat(Qt::PlainText);
  message_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  message_->setContentsMargins(20, 10, 20, 12);
  if (!message.isEmpty()) header->setContentsMargins(20, 11, 12, 4);
  top->addWidget(message_);
  layout->addWidget(top_);

  // The body starts 16 px under the strip once a body widget arrives;
  // message-only dialogs go straight from the strip to the actions.
  text_ = new QVBoxLayout;
  text_->setContentsMargins(20, 0, 20, 4);
  text_->setSpacing(16);
  layout->addLayout(text_);

  actions_ = new QHBoxLayout;
  actions_->setContentsMargins(20, 18, 20, 18);
  actions_->setSpacing(8);
  actions_->addStretch();
  layout->addLayout(actions_);

  applied_style_ = dialog_style(this);
  setStyleSheet(applied_style_);
  message_->ensurePolished();
  // Short messages keep their natural lines; long ones wrap at a fixed width
  // so the fixed-size layout gets a deterministic height.
  const QFontMetrics metrics(message_->font());
  int natural = 0;
  for (const auto& line : message.split(u'\n')) natural = std::max(natural, metrics.horizontalAdvance(line));
  if (natural > kMessageWidth) {
    message_->setWordWrap(true);
    message_->setFixedWidth(kMessageWidth + 40);
  }
  message_->setVisible(!message.isEmpty());
  refresh_icons();
}

QPushButton* ProductDialog::add_button(const QString& text, int result, ButtonRole role, QStringView icon) {
  auto* button = new QPushButton(text, this);
  button->setAutoDefault(true);
  if (role != ButtonRole::secondary)
    button->setProperty("dialogRole", role == ButtonRole::primary ? QStringLiteral("primary")
                                                                  : QStringLiteral("destructive"));
  if (!icon.isEmpty()) {
    button->setIconSize({18, 18});
    icon_buttons_.push_back({button, icon.toString(), role});
  }
  // Cancel sits left of the other actions, right after the leading stretch.
  if (result == QDialog::Rejected) actions_->insertWidget(1, button);
  else actions_->addWidget(button);
  QWidget* previous = nullptr;
  for (int index = 0; index < actions_->count(); ++index) {
    auto* widget = actions_->itemAt(index)->widget();
    if (!widget) continue;
    if (previous) setTabOrder(previous, widget);
    previous = widget;
  }
  connect(button, &QPushButton::clicked, this, [this, button, result] {
    clicked_ = button;
    // Cancel goes through reject() so subclasses observe it.
    if (result == QDialog::Rejected) reject();
    else done(result);
  });
  refresh_icons();
  return button;
}

QPushButton* ProductDialog::add_cancel_button(const QString& text) {
  auto* button = add_button(text, QDialog::Rejected);
  button->setObjectName(QStringLiteral("dialogCancel"));
  return button;
}

void ProductDialog::set_default_button(QPushButton* button) {
  if (default_) default_->setDefault(false);
  default_ = button;
  if (button) button->setDefault(true);
}

void ProductDialog::apply_body_margins() {
  if (!custom_footer_) text_->setContentsMargins(20, 16, 20, 4);
}

void ProductDialog::add_body(QWidget* widget) {
  widget->setParent(this);
  apply_body_margins();
  text_->addWidget(widget, compact_editor_ ? 1 : 0);
}

void ProductDialog::set_compact_editor() {
  // Same look as every dialog; only the window becomes resizable.
  compact_editor_ = true;
  layout()->setSizeConstraint(QLayout::SetDefaultConstraint);
}

void ProductDialog::set_custom_footer() {
  custom_footer_ = true;
  actions_->setContentsMargins(0, 0, 0, 0);
  text_->setContentsMargins(12, 12, 12, 12);
}

QLabel* ProductDialog::add_detail(const QString& text) {
  auto* detail = new QLabel(text, this);
  detail->setObjectName(QStringLiteral("dialogDetail"));
  detail->setTextFormat(Qt::PlainText);
  detail->setWordWrap(true);
  detail->setFixedWidth(kMessageWidth);
  detail->setTextInteractionFlags(Qt::TextSelectableByMouse);
  apply_body_margins();
  text_->addWidget(detail);
  return detail;
}

void ProductDialog::refresh_icons() {
  const auto ink = dialog_ink(this);
  const auto ratio = devicePixelRatioF();
  if (shows_title_icon(tone_)) {
    const auto& color = tone_ == DialogTone::error ? ink.error : ink.warning;
    title_icon_->setPixmap(ui_icon_pixmap(title_icon_name_, {16, 16}, ink_name(color), ratio));
  }
  const auto& close_ink = close_->underMouse() ? ink.t1 : ink.t3;
  close_->setIcon(QIcon(ui_icon_pixmap(u"x", close_->iconSize(), ink_name(close_ink), ratio)));
  for (const auto& entry : icon_buttons_)
    entry.button->setIcon(QIcon(ui_icon_pixmap(entry.icon, entry.button->iconSize(),
                                               ink_name(button_ink(ink, entry.role)), ratio)));
}

void ProductDialog::changeEvent(QEvent* event) {
  QDialog::changeEvent(event);
  // The theme adapter reapplies the palette on interface theme changes.
  if (event->type() == QEvent::PaletteChange && close_) {
    // Rebuild only when the theme colors changed, so restyling cannot loop.
    auto style = dialog_style(this);
    if (style != applied_style_) {
      applied_style_ = std::move(style);
      // Compiled for the new theme now: the adapter has already themed this window, so a
      // canonical sheet set here would keep Dark backgrounds on plain containers and trees.
      set_themed_style_sheet(*this, applied_style_);
    }
    refresh_icons();
    update();
  }
}

void ProductDialog::showEvent(QShowEvent* event) {
  QDialog::showEvent(event);
  if (auto* focus = initial_focus_ ? initial_focus_ : default_) focus->setFocus();
}

void ProductDialog::paintEvent(QPaintEvent*) {
  // Transparent native corners, not just a rounded border over a square window.
  const auto ink = dialog_ink(this);
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  // 10 px outer radius including the border at 100% interface rounding.
  const qreal radius = ui_corner_radius(9.5, this);
  const QRectF frame = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
  QPainterPath outline;
  outline.addRoundedRect(frame, radius, radius);
  painter.fillPath(outline, ink.s2);
  // Title bar and description strip share one recessed band.
  const QRectF band(frame.left(), frame.top(), frame.width(), top_->geometry().bottom() + 1 - frame.top());
  painter.save();
  painter.setClipPath(outline);
  painter.fillRect(band, ink.s1);
  painter.setPen(QPen(ink.s3, 1.0));
  painter.drawLine(QPointF(band.left(), band.bottom() + 0.5), QPointF(band.right(), band.bottom() + 0.5));
  painter.restore();
  painter.setPen(QPen(ink.frame, 1.0));
  painter.setBrush(Qt::NoBrush);
  painter.drawPath(outline);
}

void show_message(QWidget* parent, DialogTone tone, const QString& heading, const QString& message) {
  ProductDialog dialog(parent, heading, message, tone);
  dialog.set_default_button(dialog.add_button(QStringLiteral("Close"), QDialog::Accepted,
                                              ProductDialog::ButtonRole::primary));
  dialog.exec();
}

bool confirm_action(QWidget* parent, const QString& heading, const QString& message,
                    const QString& confirm_text, ProductDialog::ButtonRole role, const QString& object_name) {
  ProductDialog dialog(parent, heading, message,
                       role == ProductDialog::ButtonRole::destructive ? DialogTone::warning : DialogTone::question);
  if (!object_name.isEmpty()) dialog.setObjectName(object_name);
  auto* confirm = dialog.add_button(confirm_text, QDialog::Accepted, role);
  confirm->setObjectName(QStringLiteral("dialogConfirm"));
  auto* cancel = dialog.add_cancel_button();
  dialog.set_default_button(role == ProductDialog::ButtonRole::destructive ? cancel : confirm);
  return dialog.exec() == QDialog::Accepted;
}

TextPromptDialog::TextPromptDialog(QWidget* parent, const QString& heading, const QString& label,
                                   const QString& text, const QString& confirm_text)
    : ProductDialog(parent, heading, label, DialogTone::question, u"pencil") {
  setObjectName(QStringLiteral("textPromptDialog"));
  field_ = new QLineEdit(text, this);
  field_->setObjectName(QStringLiteral("dialogTextField"));
  field_->setAccessibleName(label);
  field_->setMinimumWidth(320);
  field_->selectAll();
  add_body(field_);
  auto* confirm = add_button(confirm_text, QDialog::Accepted, ButtonRole::primary);
  confirm->setObjectName(QStringLiteral("dialogConfirm"));
  add_cancel_button();
  // Enter in the field confirms; the field keeps focus for typing.
  set_default_button(confirm);
  set_initial_focus(field_);
  setTabOrder(field_, confirm);
}

QString TextPromptDialog::text_value() const { return field_->text(); }
void TextPromptDialog::set_text_value(const QString& text) { field_->setText(text); }

std::optional<QString> prompt_text(QWidget* parent, const QString& heading, const QString& label,
                                   const QString& text, const QString& confirm_text, const QString& object_name) {
  TextPromptDialog dialog(parent, heading, label, text, confirm_text);
  if (!object_name.isEmpty()) dialog.setObjectName(object_name);
  if (dialog.exec() != QDialog::Accepted) return std::nullopt;
  return dialog.text_value();
}

std::optional<QString> prompt_choice(QWidget* parent, const QString& heading, const QString& label,
                                     const QStringList& items, int current, const QString& confirm_text) {
  ProductDialog dialog(parent, heading, label, DialogTone::question, u"list");
  dialog.setObjectName(QStringLiteral("choicePromptDialog"));
  auto* choice = new QComboBox(&dialog);
  choice->setObjectName(QStringLiteral("dialogChoiceField"));
  choice->setAccessibleName(label);
  choice->addItems(items);
  choice->setCurrentIndex(std::clamp(current, 0, static_cast<int>(items.size()) - 1));
  choice->setMinimumWidth(320);
  dialog.add_body(choice);
  auto* confirm = dialog.add_button(confirm_text, QDialog::Accepted, ProductDialog::ButtonRole::primary);
  confirm->setObjectName(QStringLiteral("dialogConfirm"));
  dialog.add_cancel_button();
  dialog.set_default_button(confirm);
  dialog.set_initial_focus(choice);
  if (dialog.exec() != QDialog::Accepted || choice->currentIndex() < 0) return std::nullopt;
  return choice->currentText();
}

ProgressDialog::ProgressDialog(QWidget* parent, const QString& heading, const QString& label,
                               const QString& cancel_text)
    : ProductDialog(parent, heading, label, DialogTone::info, u"hourglass") {
  setObjectName(QStringLiteral("progressDialog"));
  setModal(false);
  bar_ = new QProgressBar(this);
  bar_->setObjectName(QStringLiteral("dialogProgress"));
  bar_->setRange(0, 0);
  bar_->setTextVisible(false);
  bar_->setFixedWidth(kMessageWidth);
  add_body(bar_);
  // Long-running label updates must not resize the window.
  message_label()->setWordWrap(true);
  message_label()->setFixedWidth(kMessageWidth + 40);
  // Without a Cancel button the operation cannot be abandoned.
  close_button()->setVisible(!cancel_text.isEmpty());
  if (!cancel_text.isEmpty()) {
    cancel_ = add_button(cancel_text, QDialog::Rejected);
    cancel_->setObjectName(QStringLiteral("dialogCancel"));
    // Enter must not abandon the operation; only an explicit click or Escape does.
    cancel_->setAutoDefault(false);
  }
}

void ProgressDialog::set_label_text(const QString& text) {
  message_label()->setText(text);
  message_label()->setVisible(!text.isEmpty());
}

void ProgressDialog::set_range(int minimum, int maximum) { bar_->setRange(minimum, maximum); }
void ProgressDialog::set_value(int value) { bar_->setValue(value); }
int ProgressDialog::value() const { return bar_->value(); }

void ProgressDialog::cancel() {
  if (canceled_ || finishing_) return;
  canceled_ = true;
  if (cancel_handler_) cancel_handler_();
  finishing_ = true;
  QDialog::reject();
}

void ProgressDialog::finish() {
  finishing_ = true;
  done(QDialog::Accepted);
}

void ProgressDialog::reject() {
  if (finishing_) {
    QDialog::reject();
    return;
  }
  // Without a Cancel button the operation cannot be abandoned.
  if (cancel_) cancel();
}

}  // namespace vecto::ui::windows
