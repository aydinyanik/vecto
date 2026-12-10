#include "primitive_catalog_popup.hpp"
#include "ui_icons.hpp"

namespace vecto::ui::windows {

PrimitiveCatalogPopup::PrimitiveCatalogPopup(QAction* rectangle, QAction* background, const std::array<QAction*, 29>& primitives,
                      QWidget* parent)
  : QFrame(parent, Qt::Popup | Qt::FramelessWindowHint) {
  setObjectName(QStringLiteral("PrimitiveTwoColumnCatalog"));
  setAccessibleName(QStringLiteral("Shape primitives by category"));
  setFrameShape(QFrame::StyledPanel);
  setStyleSheet(QStringLiteral(
      "QFrame#PrimitiveTwoColumnCatalog{background:#242523;border:1px solid #555853;}"
      "QFrame#PrimitiveTwoColumnCatalog>QWidget{background:transparent;}"
      "QLabel[primitiveCategoryHeader=true]{background:transparent;color:#9EA29D;font-weight:600;"
      "padding:7px 5px 3px 5px;}"
      "QToolButton{color:#ECEDE9;background:transparent;border:0;border-radius:4px;"
      "padding:4px 7px;text-align:left;}"
      "QToolButton:hover,QToolButton:focus{background:#383A37;}"));
  auto* columns = new QHBoxLayout(this);
  columns->setContentsMargins(8, 8, 8, 8);
  columns->setSpacing(20);
  auto* left = make_column();
  auto* right = make_column();
  add_section(left, QStringLiteral("Basic Geometry"),
              {rectangle, background, primitives[0], primitives[4], primitives[6], primitives[8],
               primitives[12], primitives[13]});
  add_section(left, QStringLiteral("Radial & Angular"),
              {primitives[1], primitives[2], primitives[3], primitives[5],
                primitives[10], primitives[11], primitives[20], primitives[21], primitives[22], primitives[23]});
  add_section(right, QStringLiteral("Technical & Diagram"),
                {primitives[7], primitives[9], primitives[24], primitives[25], primitives[26], primitives[27], primitives[28]});
  add_section(right, QStringLiteral("Symbols & Organic"),
              {primitives[14], primitives[15], primitives[16], primitives[17],
               primitives[18], primitives[19]});
  left->addStretch(1);
  right->addStretch(1);
  auto* left_widget = new QWidget(this); left_widget->setLayout(left);
  auto* right_widget = new QWidget(this); right_widget->setLayout(right);
  columns->addWidget(left_widget);
  columns->addWidget(right_widget);
  setFixedWidth(396);
}

void PrimitiveCatalogPopup::setClosedCallback(std::function<void()> callback) {
  closed_ = std::move(callback);
}

void PrimitiveCatalogPopup::setActivationCallback(std::function<void(QAction*, Qt::KeyboardModifiers)> callback) {
  activated_ = std::move(callback);
}

void PrimitiveCatalogPopup::showBeside(QWidget* anchor) {
  if (!anchor) return;
  adjustSize();
  QPoint position = anchor->mapToGlobal(QPoint(anchor->width() + 5, 0));
  if (auto* screen = QGuiApplication::screenAt(position)) {
    const QRect available = screen->availableGeometry();
    position.setX(std::clamp(position.x(), available.left(),
                             available.right() - width() + 1));
    position.setY(std::clamp(position.y(), available.top(),
                             available.bottom() - height() + 1));
  }
  move(position);
  show();
  raise();
  activateWindow();
  if (auto* first = findChild<QToolButton*>()) first->setFocus(Qt::PopupFocusReason);
}

bool PrimitiveCatalogPopup::eventFilter(QObject* watched, QEvent* event) {
  if (event->type() == QEvent::MouseButtonRelease) {
    const auto* mouse = static_cast<QMouseEvent*>(event);
    if (mouse->button() == Qt::LeftButton && isVisible()) {
      if (auto* button = qobject_cast<QToolButton*>(watched)) {
        activate(button, mouse->modifiers());
        return true;
      }
    }
  }
  if (event->type() == QEvent::KeyPress) {
    const auto* key = static_cast<QKeyEvent*>(event);
    if (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) {
      if (auto* button = qobject_cast<QToolButton*>(watched)) {
        activate(button, key->modifiers());
        return true;
      }
    }
  }
  return QFrame::eventFilter(watched, event);
}

void PrimitiveCatalogPopup::mouseReleaseEvent(QMouseEvent* event) {
  if (event->button() == Qt::LeftButton) {
    QWidget* target = childAt(event->position().toPoint());
    while (target && target != this) {
      if (auto* button = qobject_cast<QToolButton*>(target)) {
        activate(button, event->modifiers());
        event->accept();
        return;
      }
      target = target->parentWidget();
    }
  }
  QFrame::mouseReleaseEvent(event);
}

void PrimitiveCatalogPopup::hideEvent(QHideEvent* event) {
  releaseMouse();
  QFrame::hideEvent(event);
  if (closed_) closed_();
}

void PrimitiveCatalogPopup::activate(QToolButton* button, Qt::KeyboardModifiers modifiers) {
  for (const auto& [entry, action] : entries_) {
    if (entry != button || !action->isEnabled()) continue;
    hide();
    if (activated_) activated_(action, modifiers);
    else action->trigger();
    return;
  }
}

QVBoxLayout* PrimitiveCatalogPopup::make_column() {
  auto* result = new QVBoxLayout;
  result->setContentsMargins(0, 0, 0, 0);
  result->setSpacing(2);
  return result;
}

void PrimitiveCatalogPopup::add_section(QVBoxLayout* layout, QString title,
                 std::initializer_list<QAction*> actions) {
  auto* header = new QLabel(std::move(title), this);
  header->setProperty("primitiveCategoryHeader", true);
  layout->addWidget(header);
  for (auto* action : actions) {
    auto* button = new QToolButton(this);
    button->setObjectName(QStringLiteral("Catalog_") + action->objectName());
    button->setText(action->text());
    button->setIcon(action->icon());
    button->setIconSize(kFlyoutIconSize);
    button->setToolTip(action->toolTip());
    button->setEnabled(action->isEnabled());
    entries_.emplace_back(button, action);
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    button->setAutoRaise(true);
    button->setMinimumSize(170, 32);
    button->setFocusPolicy(Qt::StrongFocus);
    button->installEventFilter(this);
    connect(button, &QToolButton::clicked, this, [this, button] {
      activate(button, QGuiApplication::keyboardModifiers());
    });
    layout->addWidget(button);
  }
}

}  // namespace vecto::ui::windows
