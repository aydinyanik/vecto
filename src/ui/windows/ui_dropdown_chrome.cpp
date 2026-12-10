#include "ui_icons.hpp"

#include <QtGui/QFontMetricsF>

namespace vecto::ui::windows {

namespace {
constexpr int kToolbarDropdownHeight = 28;
constexpr int kDropdownTextInset = 10;
constexpr int kDropdownChevronGap = 8;
constexpr int kDropdownChevronSize = 14;
constexpr int kDropdownChevronInset = 10;

int dropdown_width(QAbstractButton& label) {
  label.ensurePolished();  // the stylesheet font decides the text width
  const auto text = static_cast<int>(std::ceil(QFontMetricsF(label.font()).horizontalAdvance(label.text())));
  return kDropdownTextInset + text + kDropdownChevronGap + kDropdownChevronSize + kDropdownChevronInset;
}
}  // namespace

// The stylesheet pads these buttons 9 px left (inside the 1 px border) and 7 px
// right; the right-to-left icon cell is the 14 px chevron plus 2 px on each side.
void fit_dropdown_button(QAbstractButton& button) {
  button.setFixedSize(dropdown_width(button), kToolbarDropdownHeight);
}

// The label's stylesheet pads 4 px left, so its centered text starts at the inset
// and ends at the gap; the chevron button centers its 14 px icon in 20 px.
void fit_split_dropdown(QWidget& frame, QAbstractButton& label, QWidget& chevron) {
  const int width = dropdown_width(label);
  const int chevron_x = width - kDropdownChevronInset - kDropdownChevronSize - 3;
  frame.setFixedSize(width, kToolbarDropdownHeight);
  label.setGeometry(1, 1, chevron_x - 1, kToolbarDropdownHeight - 2);
  chevron.setGeometry(chevron_x, 1, kDropdownChevronSize + 6, kToolbarDropdownHeight - 2);
}

QRect dropdown_chevron_rect(const QWidget& widget) {
  return {widget.isRightToLeft() ? 10 : widget.width() - 24,
          (widget.height() - 14) / 2, 14, 14};
}

QPixmap dropdown_chevron_pixmap(const QWidget& widget) {
  const auto color = widget.palette().color(
      widget.isEnabled() ? QPalette::Active : QPalette::Disabled,
      QPalette::ButtonText);
  return ui_icon_pixmap(u"chevron-down", {14, 14}, color.name().toLatin1(),
                        widget.devicePixelRatioF());
}

ComboBoxChevron::ComboBoxChevron(QComboBox* combo)
  : QWidget(combo), combo_(combo) {
  setObjectName(QStringLiteral("vectoComboChevron"));
  setAttribute(Qt::WA_TransparentForMouseEvents);
  setFocusPolicy(Qt::NoFocus);
  combo_->installEventFilter(this);
  new DropdownScrollControl(combo_);
  reposition();
  show();
}

void ComboBoxChevron::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.drawPixmap(QPoint{}, dropdown_chevron_pixmap(*combo_));
}

bool ComboBoxChevron::eventFilter(QObject* watched, QEvent* event) {
  if (watched != combo_) return false;
  switch (event->type()) {
    case QEvent::Resize:
    case QEvent::Show:
    case QEvent::StyleChange:
    case QEvent::LayoutDirectionChange:
      reposition();
      break;
    case QEvent::EnabledChange:
    case QEvent::PaletteChange:
    case QEvent::DevicePixelRatioChange:
      update();
      break;
    default:
      break;
  }
  return false;
}

void ComboBoxChevron::reposition() {
  setGeometry(dropdown_chevron_rect(*combo_));
  raise();
  update();
}

IconButtonState::IconButtonState(QAbstractButton *button)
  : QObject(button), button_(button) {
  button_->installEventFilter(this);
  connect(button_, &QAbstractButton::toggled, this, [this] { apply(); });
  connect(button_, &QAbstractButton::pressed, this, [this] {
    pressed_ = true;
    apply();
  });
  connect(button_, &QAbstractButton::released, this, [this] {
    pressed_ = false;
    QTimer::singleShot(0, this, [this] { apply(); });
  });
}

void IconButtonState::configure(QStringView icon, QSize size) {
  icon_ = icon.toString();
  size_ = size;
  apply();
}

bool IconButtonState::eventFilter(QObject *watched, QEvent *event) {
  if (watched != button_)
    return false;
  switch (event->type()) {
  case QEvent::Enter:
    hovered_ = true;
    apply();
    break;
  case QEvent::Leave:
    hovered_ = false;
    pressed_ = false;
    apply();
    break;
  case QEvent::EnabledChange:
    apply();
    break;
  case QEvent::Show:
  case QEvent::PaletteChange:
  case QEvent::ScreenChangeInternal:
  case QEvent::DevicePixelRatioChange:
    apply();
    break;
  default:
    break;
  }
  return false;
}

void IconButtonState::apply() {
  const bool muted = button_->property("mutedDockButton").toBool();
  const bool favorite = button_->property("artboardFavorite").toBool();
  const bool playback = icon_ == QStringLiteral("play") || icon_ == QStringLiteral("pause");
  const bool rail = button_->property("toolRailButton").toBool();
  // Destructive actions (delete/remove) keep a red tint in every state.
  const bool destructive = button_->property("destructiveIcon").toBool();
  const char *color = destructive ? (pressed_ ? "#C2413A" : hovered_ ? "#FF6E66" : "#E5534B")
      : playback ? "#EF9A35" : favorite
      ? (hovered_ ? "#FFFFFF" : button_->isChecked() ? "#E6E6E6" : "#858782")
      : muted
      ? (button_->isChecked() || pressed_ ? "#A86E3C"
         : hovered_                       ? "#B4B6B0"
                                           : "#858782")
      : (button_->isChecked() || pressed_ ? (rail ? "#FBAA2B" : "#D48643")
         : hovered_                       ? "#FFFFFF"
                                           : "#CCCCCC");
  const auto source_tint = destructive ? QByteArray(color)
      : neutral_theme_style(QString::fromLatin1(color)).toLatin1();
  const auto tint = theme_ink_color(QColor(QString::fromLatin1(source_tint))).name().toLatin1();
  const auto dpr = std::max<qreal>(1.0, button_->devicePixelRatioF());
  // Follows the button's current screen: a fractional-scale icon size is
  // re-snapped when the window moves between displays. Only a size this state
  // set is replaced; a caller's later setIconSize stays.
  const auto icon_size = pixel_exact_icon_size(size_, dpr);
  if (const auto current = button_->iconSize();
      current != icon_size && (current == size_ || current == rendered_size_))
    button_->setIconSize(icon_size);
  // Retain QIcon's identity as well as its pixels: replacing an unchanged icon
  // on every refresh fills Qt's generated-pixmap cache with redundant entries.
  // A QToolButton default action replaces the icon externally; re-apply then.
  if (rendered_icon_ == icon_ && rendered_size_ == icon_size &&
      rendered_tint_ == tint && rendered_dpr_ == dpr &&
      button_->icon().cacheKey() == rendered_key_)
    return;
  button_->setIcon(ui_icon(icon_, icon_size, source_tint, dpr));
  rendered_key_ = button_->icon().cacheKey();
  rendered_icon_ = icon_;
  rendered_size_ = icon_size;
  rendered_tint_ = tint;
  rendered_dpr_ = dpr;
}

}  // namespace vecto::ui::windows
