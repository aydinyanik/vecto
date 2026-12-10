#include "blend_mode_popup.hpp"
#include "../system_cursor.hpp"
#include "../tablet_input.hpp"

namespace vecto::ui::windows {

vecto::core::BlendMode BlendModePreviewButton::mode() const noexcept { return mode_; }

BlendModePopup::BlendModePopup(QWidget* parent)
  : QFrame(parent, Qt::Popup | Qt::FramelessWindowHint) {
  setObjectName(QStringLiteral("BlendModeTwoColumnPopup"));
  setAccessibleName(QStringLiteral("Blend modes by category"));
  setFrameShape(QFrame::StyledPanel);
  setStyleSheet(QStringLiteral(
      "QFrame#BlendModeTwoColumnPopup{background:#242523;border:1px solid #555853;}"
      "QFrame#BlendModeTwoColumnPopup>QWidget{background:transparent;}"
      "QLabel[blendCategoryHeader=true]{background:transparent;color:#9EA29D;font-weight:600;"
      "padding:7px 5px 3px 5px;}"
      "QPushButton[blendModeItem=true]{color:#ECEDE9;background:transparent;border:0;"
      "border-radius:4px;padding:3px 8px;text-align:left;outline:0;}"
      "QPushButton[blendModeItem=true]:hover,QPushButton[blendModeItem=true]:focus{"
      "background:#383A37;}"
      "QPushButton[blendModeCurrent=true]{font-weight:600;}"));
  auto* columns = new QHBoxLayout(this);
  columns->setContentsMargins(8, 8, 8, 8);
  columns->setSpacing(18);
  auto* left_layout = column();
  auto* right_layout = column();

  add_section(left_layout, QStringLiteral("NORMAL"),
              {core::BlendMode::normal, core::BlendMode::pigment,
               core::BlendMode::pass_through});
  add_section(left_layout, QStringLiteral("DARKEN"),
              {core::BlendMode::darken, core::BlendMode::multiply,
               core::BlendMode::color_burn, core::BlendMode::linear_burn,
               core::BlendMode::darker_color});
  add_section(left_layout, QStringLiteral("LIGHTEN"),
              {core::BlendMode::lighten, core::BlendMode::screen,
               core::BlendMode::color_dodge, core::BlendMode::add,
               core::BlendMode::lighter_color});
  add_section(left_layout, QStringLiteral("INVERSION"),
              {core::BlendMode::difference, core::BlendMode::exclusion,
               core::BlendMode::subtract, core::BlendMode::divide});

  add_section(right_layout, QStringLiteral("CONTRAST"),
              {core::BlendMode::overlay, core::BlendMode::soft_light,
               core::BlendMode::hard_light, core::BlendMode::vivid_light,
               core::BlendMode::linear_light, core::BlendMode::pin_light,
               core::BlendMode::hard_mix});
  add_section(right_layout, QStringLiteral("COMPONENT"),
              {core::BlendMode::hue, core::BlendMode::saturation,
               core::BlendMode::color, core::BlendMode::luminosity});
  add_section(right_layout, QStringLiteral("ADDITIONAL"),
              {core::BlendMode::average, core::BlendMode::negation,
               core::BlendMode::reflect, core::BlendMode::glow,
               core::BlendMode::contrast_negate});
  add_section(right_layout, QStringLiteral("MASKING"),
              {core::BlendMode::erase});
  left_layout->addStretch(1);
  right_layout->addStretch(1);
  auto* left = new QWidget(this); left->setLayout(left_layout);
  auto* right = new QWidget(this); right->setLayout(right_layout);
  columns->addWidget(left);
  columns->addWidget(right);
  setFixedWidth(410);
}

void BlendModePopup::setCallbacks(ModeCallback preview, std::function<void()> cancel,
                  ModeCallback commit) {
  preview_ = std::move(preview);
  cancel_ = std::move(cancel);
  commit_ = std::move(commit);
}

void BlendModePopup::setCurrentMode(core::BlendMode mode) {
  current_ = mode;
  for (auto* button : buttons_) {
    const bool current = button->mode() == mode;
    const auto previous = button->property("blendModeCurrent");
    if (previous.isValid() && previous.toBool() == current) continue;
    button->setProperty("blendModeCurrent", current);
    button->setAccessibleDescription(current ? QStringLiteral("Current blend mode")
                                             : QString{});
    button->style()->unpolish(button);
    button->style()->polish(button);
  }
}

void BlendModePopup::setAllowPassThrough(bool allow) {
  if (pass_through_) pass_through_->setVisible(allow);
}

void BlendModePopup::showAt(QWidget* anchor) {
  if (!anchor) return;
  committed_ = false;
  previewing_.reset();
  adjustSize();
  QPoint position = anchor->mapToGlobal(QPoint(0, anchor->height() + 4));
  if (auto* screen = QGuiApplication::screenAt(position)) {
    const QRect available = screen->availableGeometry();
    if (position.y() + height() > available.bottom())
      position.setY(anchor->mapToGlobal(QPoint(0, -height() - 4)).y());
    position.setX(std::clamp(position.x(), available.left(),
                             available.right() - width() + 1));
    position.setY(std::clamp(position.y(), available.top(),
                             available.bottom() - height() + 1));
  }
  move(position); show(); raise(); activateWindow();
  auto found = std::ranges::find(buttons_, current_, &BlendModePreviewButton::mode);
  auto* focus = found != buttons_.end() && (*found)->isVisible()
      ? *found : buttons_.front();
  focus->setFocus(Qt::PopupFocusReason);
}

void BlendModePopup::preview(core::BlendMode mode) {
  if (committed_ || previewing_ == mode) return;
  // Opening focuses the current mode's button. Previewing the unchanged mode would
  // re-render the canvas for nothing; only a different mode starts a preview.
  if (!previewing_ && mode == current_) return;
  // Keep one preview transaction alive while moving between entries. Each
  // mode replaces the previous preview directly instead of briefly restoring
  // the committed value between adjacent buttons.
  previewing_ = mode;
  if (preview_) preview_(mode);
}

void BlendModePopup::deferCancel(core::BlendMode mode) {
  // Give the next adjacent button's enter event time to replace this preview
  // across the one-pixel layout seam. If no button is entered, restore the
  // committed mode normally.
  QTimer::singleShot(35, this, [this, mode] {
    if (committed_ || previewing_ != mode) return;
    previewing_.reset();
    if (cancel_) cancel_();
  });
}

void BlendModePopup::editValue(core::BlendMode mode) {
  committed_ = false;
  commit(mode);
}

void BlendModePopup::commit(core::BlendMode mode) {
  if (committed_) return;
  const QPointer<BlendModePopup> alive(this);
  if (previewing_ != mode) preview(mode);
  if (!alive) return;
  committed_ = true;
  previewing_.reset();
  const auto submit = commit_;
  if (submit) submit(mode);
  if (alive) hide();
}

bool BlendModePopup::eventFilter(QObject* watched, QEvent* event) {
  auto* button = dynamic_cast<BlendModePreviewButton*>(watched);
  if (!button || event->type() != QEvent::KeyPress)
    return QFrame::eventFilter(watched, event);
  auto* key = static_cast<QKeyEvent*>(event);
  if (key->key() == Qt::Key_Escape) { hide(); return true; }
  const auto visible = visible_buttons();
  const auto found = std::ranges::find(visible, button);
  if (found == visible.end()) return false;
  const int index = static_cast<int>(found - visible.begin());
  int next = index;
  if (key->key() == Qt::Key_Down || key->key() == Qt::Key_Right) ++next;
  else if (key->key() == Qt::Key_Up || key->key() == Qt::Key_Left) --next;
  else if (!key->text().isEmpty()) {
    const QString needle = key->text().toLower();
    for (int offset = 1; offset <= static_cast<int>(visible.size()); ++offset) {
      const int candidate = (index + offset) % static_cast<int>(visible.size());
      if (visible[candidate]->text().toLower().startsWith(needle)) {
        visible[candidate]->setFocus(Qt::TabFocusReason);
        return true;
      }
    }
    return false;
  } else return false;
  next = (next + static_cast<int>(visible.size())) % static_cast<int>(visible.size());
  visible[static_cast<std::size_t>(next)]->setFocus(Qt::TabFocusReason);
  return true;
}

void BlendModePopup::hideEvent(QHideEvent* event) {
  if (!committed_ && previewing_ && cancel_) cancel_();
  previewing_.reset();
  QFrame::hideEvent(event);
}

QVBoxLayout* BlendModePopup::column() {
  auto* result = new QVBoxLayout;
  result->setContentsMargins(0, 0, 0, 0);
  result->setSpacing(1);
  return result;
}

void BlendModePopup::add_section(QVBoxLayout* layout, QString title,
                 std::initializer_list<core::BlendMode> modes) {
  auto* header = new QLabel(std::move(title), this);
  header->setProperty("blendCategoryHeader", true);
  layout->addWidget(header);
  for (const auto mode : modes) {
    auto* button = new BlendModePreviewButton(mode, *this, this);
    button->setProperty("blendModeItem", true);
    const auto name = core::blend_mode_name(mode);
    const auto displayed = core::blend_mode_display_name(mode);
    button->setObjectName(QStringLiteral("BlendMode_") +
        QString::fromLatin1(name.data(), static_cast<qsizetype>(name.size())));
    button->setText(QString::fromLatin1(
        displayed.data(), static_cast<qsizetype>(displayed.size())));
    button->setAccessibleName(button->text() + QStringLiteral(" blend mode"));
    button->setMinimumSize(178, 25);
    button->setFocusPolicy(Qt::StrongFocus);
    button->installEventFilter(this);
    connect(button, &QPushButton::clicked, this,
            [this, mode] { commit(mode); });
    layout->addWidget(button);
    buttons_.push_back(button);
    if (mode == core::BlendMode::pass_through) pass_through_ = button;
  }
}

std::vector<BlendModePreviewButton*> BlendModePopup::visible_buttons() const {
  std::vector<BlendModePreviewButton*> result;
  for (auto* button : buttons_) if (button->isVisible()) result.push_back(button);
  return result;
}

BlendModePreviewButton::BlendModePreviewButton(
    core::BlendMode mode, BlendModePopup& popup, QWidget* parent)
    : QPushButton(parent), mode_(mode), popup_(popup) {
  setCursor(system_cursor(Qt::PointingHandCursor));
}

void BlendModePreviewButton::enterEvent(QEnterEvent* event) {
  QPushButton::enterEvent(event);
  if (isEnabled() && !vecto::ui::TabletInput::parked_pointer(*event)) popup_.preview(mode_);
}

void BlendModePreviewButton::leaveEvent(QEvent* event) {
  QPushButton::leaveEvent(event);
  if (!hasFocus()) popup_.deferCancel(mode_);
}

void BlendModePreviewButton::focusInEvent(QFocusEvent* event) {
  QPushButton::focusInEvent(event); if (isEnabled()) popup_.preview(mode_);
}

void BlendModePreviewButton::focusOutEvent(QFocusEvent* event) {
  QPushButton::focusOutEvent(event); popup_.deferCancel(mode_);
}

BlendModeButton::BlendModeButton(QWidget* parent)
  : QToolButton(parent) {
  setObjectName(QStringLiteral("BlendModeButton"));
  setAccessibleName(QStringLiteral("Blend mode"));
  setToolButtonStyle(Qt::ToolButtonTextOnly);
  setFocusPolicy(Qt::StrongFocus);
  setMinimumWidth(112);
  setFixedHeight(34);
  setStyleSheet(QStringLiteral(
      "QToolButton{background:#191A18;color:#CCCCCC;border:1px solid #3A3A3A;"
      "border-radius:6px;padding:4px 22px 4px 8px;text-align:left;}"
      "QToolButton:hover{background:#303030;border-color:#4A4A4A;}"
      "QToolButton:focus{background:#343631;}"
      "QToolButton:disabled{background:#191A18;color:#666666;border-color:#3A3A3A;}"));
  setToolTip(QStringLiteral("Choose a blend mode; hover or focus previews live"));
  connect(this, &QToolButton::clicked, this, [this] { popup()->showAt(this); });
  setMode(core::BlendMode::normal, false);
  setDefaultValue(core::BlendMode::normal);
}

void BlendModeButton::setDefaultValue(core::BlendMode value) {
  if (default_bound_ && default_mode_ == value) return;
  default_mode_ = value; default_bound_ = true;
  bind_property_default(this, value, [self = QPointer<BlendModeButton>(this)](core::BlendMode next) {
    if (self) self->popup()->editValue(next);
  });
}

void BlendModeButton::setCallbacks(BlendModePopup::ModeCallback preview,
                  std::function<void()> cancel,
                  BlendModePopup::ModeCallback commit) {
  preview_ = std::move(preview);
  cancel_ = std::move(cancel);
  commit_ = std::move(commit);
  if (popup_) popup_->setCallbacks(preview_, cancel_, commit_);
}

void BlendModeButton::setMode(core::BlendMode mode, bool mixed) {
  mode_ = mode; mixed_ = mixed;
  const auto displayed = core::blend_mode_display_name(mode);
  setText(mixed ? QStringLiteral("— Mixed —")
                : QString::fromLatin1(displayed.data(),
                      static_cast<qsizetype>(displayed.size())));
  setAccessibleDescription(mixed ? QStringLiteral("Multiple blend modes") : QString{});
  if (popup_) popup_->setCurrentMode(mode);
}

void BlendModeButton::setAllowPassThrough(bool allow) {
  allow_pass_through_ = allow;
  if (popup_) popup_->setAllowPassThrough(allow);
}

core::BlendMode BlendModeButton::mode() const noexcept { return mode_; }

BlendModePopup* BlendModeButton::popup() const {
  if (!popup_) {
    popup_ = new BlendModePopup(const_cast<BlendModeButton*>(this));
    popup_->setCallbacks(preview_, cancel_, commit_);
    popup_->setAllowPassThrough(allow_pass_through_);
    popup_->setCurrentMode(mode_);
  }
  return popup_;
}

void BlendModeButton::paintEvent(QPaintEvent* event) {
  QToolButton::paintEvent(event);
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing, true);
  painter.setPen(QPen(isEnabled() ? QColor(QStringLiteral("#858B88"))
                                  : QColor(QStringLiteral("#626663")),
                      1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  const qreal center_x = width() - 14.0;
  const qreal center_y = height() * 0.5;
  QPainterPath chevron;
  chevron.moveTo(center_x - 4.0, center_y - 2.0);
  chevron.lineTo(center_x, center_y + 2.0);
  chevron.lineTo(center_x + 4.0, center_y - 2.0);
  painter.drawPath(chevron);
}

}  // namespace vecto::ui::windows
