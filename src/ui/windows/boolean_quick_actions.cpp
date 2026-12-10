#include "boolean_quick_actions.hpp"
#include "vecto/core/editor_services.hpp"
#include "vecto/core/session_commands.hpp"
#include "vecto/core/creation_commands.hpp"
#include "../system_cursor.hpp"
#include "../tablet_input.hpp"

namespace vecto::ui::windows {

BooleanQuickActions::BooleanQuickActions(core::EditorServices& editor, std::function<void()> scene_changed,
                    std::function<void()> committed,
                    std::function<void(QString)> failed,
                    QWidget* parent, QWidget* anchor)
  : QFrame(parent), editor_(editor), scene_changed_(std::move(scene_changed)),
      committed_(std::move(committed)), failed_(std::move(failed)), anchor_(anchor) {
  setObjectName(QStringLiteral("booleanQuickActions"));
  setAccessibleName(QStringLiteral("Boolean quick actions"));
  setAccessibleDescription(QStringLiteral(
      "Hover an operation to preview it; click to confirm one undoable live operation"));

  static constexpr std::array<QStringView, 5> labels{
      u"Unite", u"Subtract", u"Intersect", u"Exclude", u"Compound"};
  static constexpr std::array<QStringView, 5> icons{
      u"squares-unite", u"squares-subtract", u"squares-intersect",
      u"squares-exclude", u"combine"};
  static constexpr std::array<core::BooleanMode, 5> modes{
      core::BooleanMode::union_, core::BooleanMode::difference,
      core::BooleanMode::intersection, core::BooleanMode::xor_,
      core::BooleanMode::compound};

  auto* row = new QHBoxLayout(this);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(0);
  row->setSizeConstraint(QLayout::SetFixedSize);
  for (std::size_t index = 0; index < buttons_.size(); ++index) {
    auto* button = new QPushButton(this);
    button->setObjectName(QStringLiteral("BooleanQuick") + labels[index].toString());
    button->setAccessibleName(labels[index].toString() +
                              QStringLiteral(" selected objects"));
    button->setToolTip(labels[index].toString() + QStringLiteral(
        " selected objects · hover previews · click confirms"));
    button->setIcon(ui_icon(icons[index], {16, 16}, "#B8BAB4"));
    button->setIconSize({16, 16});
    button->setFixedHeight(32);
    button->setCursor(system_cursor(Qt::PointingHandCursor));
    button->setProperty("booleanQuickAction", true);
    button->installEventFilter(this);
    connect(button, &QPushButton::clicked, this,
            [this, mode = modes[index], button] { confirm(mode, button); });
    row->addWidget(button);
    buttons_[index] = button;
    labels_[index] = labels[index].toString();
    icons_[index] = icons[index].toString();
    modes_[index] = modes[index];
  }
  row->activate();
  if (anchor_) {
    anchor_->installEventFilter(this);
    if (parent) parent->installEventFilter(this);
  }
  updateLayout();
  setVisible(false);
}

BooleanQuickActions::~BooleanQuickActions() {
  // Do not leave transient hierarchy intent behind if the window closes while
  // a hovered preview is active.
  if (preview_active_ && editor_.session.transaction_active())
    (void)editor_.session.cancel_transaction();
}

void BooleanQuickActions::refresh() {
  updateLayout();
  if (preview_active_) return;
  setVisible(editor_.creation.boolean_operation_eligible());
}

bool BooleanQuickActions::previewActive() const noexcept { return preview_active_; }

void BooleanQuickActions::cancelPreview() {
  if (!preview_active_) return;
  preview_active_ = false;
  preview_button_ = nullptr;
  if (editor_.session.transaction_active()) {
    const auto result = editor_.session.cancel_transaction();
    if (!result.ok) failed_(QString::fromStdString(result.message));
  }
  restore_icons();
  scene_changed_();
}

bool BooleanQuickActions::event(QEvent* event) {
  const bool handled = QFrame::event(event);
  if (event->type() == QEvent::LayoutRequest && buttons_.back()) updateLayout();
  return handled;
}

bool BooleanQuickActions::eventFilter(QObject* watched, QEvent* event) {
  if ((watched == anchor_ && (event->type() == QEvent::Move ||
                             event->type() == QEvent::Resize)) ||
      (watched == parentWidget() && event->type() == QEvent::Resize)) {
    updateLayout();
  }
  auto* button = qobject_cast<QPushButton*>(watched);
  if (!button) return QFrame::eventFilter(watched, event);
  const auto found = std::ranges::find(buttons_, button);
  if (found == buttons_.end()) return QFrame::eventFilter(watched, event);
  const auto index = static_cast<std::size_t>(found - buttons_.begin());
  if (event->type() == QEvent::Enter) {
    // A bar appearing under the pointer the pen left parked is not a hover.
    if (!vecto::ui::TabletInput::parked_pointer(*static_cast<QEnterEvent*>(event))) beginPreview(modes_[index], button);
  } else if (event->type() == QEvent::Leave) {
    if (preview_button_ == button) cancelPreview();
  } else if (event->type() == QEvent::KeyPress &&
             static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape &&
             preview_active_) {
    cancelPreview();
    return true;
  }
  return QFrame::eventFilter(watched, event);
}

void BooleanQuickActions::updateLayout() {
  std::array<int, 5> labelled_widths{};
  int labelled_width{};
  for (std::size_t index = 0; index < buttons_.size(); ++index) {
    buttons_[index]->ensurePolished();
    // Icon, label gap, horizontal padding and border, in logical pixels.
    labelled_widths[index] = 40 +
        QFontMetrics(buttons_[index]->font()).horizontalAdvance(labels_[index]);
    labelled_width += labelled_widths[index];
  }
  const int left = anchor_ ? anchor_->x() + anchor_->width() + 10 : x();
  const bool show_labels = !anchor_ || !parentWidget() ||
      left + labelled_width + 12 <= parentWidget()->width();
  for (std::size_t index = 0; index < buttons_.size(); ++index) {
    buttons_[index]->setText(show_labels ? labels_[index] : QString{});
    buttons_[index]->setFixedWidth(show_labels ? labelled_widths[index] : 32);
  }
  layout()->activate();
  if (!anchor_) return;
  // Anchor and actions are canvas-local siblings. Follow the live label width
  // rather than clamping left and letting Shape/Transform cover the actions.
  move(left, anchor_->y() + (anchor_->height() - height()) / 2);
}

void BooleanQuickActions::beginPreview(core::BooleanMode mode, QPushButton* button) {
  if (preview_button_ == button || !editor_.creation.boolean_operation_eligible()) return;
  if (preview_active_) cancelPreview();
  if (editor_.session.transaction_active()) return;
  auto result = editor_.session.begin_transaction(actionLabel(mode).toStdString());
  if (result.ok)
    result = editor_.creation.create_boolean(core::CreationMode::parent, mode);
  if (!result.ok) {
    if (editor_.session.transaction_active()) (void)editor_.session.cancel_transaction();
    failed_(QString::fromStdString(result.message));
    return;
  }
  preview_active_ = true;
  preview_button_ = button;
  button->setIcon(ui_icon(icons_[indexOf(button)], {16, 16}, "#F3A65A"));
  scene_changed_();
}

void BooleanQuickActions::confirm(core::BooleanMode mode, QPushButton* button) {
  if (!preview_active_ || preview_button_ != button) {
    if (preview_active_) cancelPreview();
    if (editor_.session.transaction_active()) return;
    const auto result = editor_.creation.create_boolean(core::CreationMode::parent, mode);
    if (!result.ok) failed_(QString::fromStdString(result.message));
    else committed_();
    return;
  }
  preview_active_ = false;
  preview_button_ = nullptr;
  const auto result = editor_.session.commit_transaction();
  restore_icons();
  if (!result.ok) {
    failed_(QString::fromStdString(result.message));
    return;
  }
  committed_();
}

std::size_t BooleanQuickActions::indexOf(const QPushButton* button) const {
return static_cast<std::size_t>(
std::ranges::find(buttons_, button) - buttons_.begin());
}

QString BooleanQuickActions::actionLabel(core::BooleanMode mode) {
switch (mode) {
case core::BooleanMode::union_: return QStringLiteral("Unite Selection");
case core::BooleanMode::difference: return QStringLiteral("Subtract Selection");
case core::BooleanMode::intersection: return QStringLiteral("Intersect Selection");
case core::BooleanMode::xor_: return QStringLiteral("Exclude Selection");
case core::BooleanMode::compound: return QStringLiteral("Create Compound");
case core::BooleanMode::punch: return QStringLiteral("Create Punch");
}
return QStringLiteral("Boolean Operation");
}

void BooleanQuickActions::restore_icons() {
  for (std::size_t index = 0; index < buttons_.size(); ++index)
    buttons_[index]->setIcon(ui_icon(icons_[index], {16, 16}, "#B8BAB4"));
}

}  // namespace vecto::ui::windows
