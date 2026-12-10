#include "ui_icons.hpp"

#include <QtCore/QPointer>
#include <QtWidgets/QAbstractScrollArea>
#include <QtWidgets/QApplication>
#include <QtWidgets/QMenu>
#include <QtWidgets/QMenuBar>
#include <QtWidgets/QScrollBar>
#include <cmath>

namespace vecto::ui::windows {

namespace {
// A scroll area above `widget` (in its window) that can scroll now. Only there does the wheel scroll the
// panel past an unfocused dropdown or numeric field; elsewhere (toolbars, popups, dialogs) it steps them.
bool panel_scrolls_under(const QWidget* widget) {
  for (auto* parent = widget ? widget->parentWidget() : nullptr; parent; parent = parent->parentWidget()) {
    if (const auto* area = qobject_cast<const QAbstractScrollArea*>(parent);
        area && (area->verticalScrollBar()->maximum() > area->verticalScrollBar()->minimum() ||
                 area->horizontalScrollBar()->maximum() > area->horizontalScrollBar()->minimum())) return true;
    if (parent->isWindow()) break;
  }
  return false;
}

#ifdef Q_OS_WIN
// The menu bar Qt's Windows style would find below `window`. The search walks the window's whole widget
// tree, so its result is kept while that window stays the active one, including "has no menu bar".
const QMenuBar* menu_bar_below(QWidget* window) {
  static QPointer<QWidget> searched;
  static QPointer<QMenuBar> found;
  static bool has_menu_bar = false;
  if (searched != window || (has_menu_bar && !found)) {
    searched = window;
    found = window->findChild<QMenuBar*>();
    has_menu_bar = !found.isNull();
  }
  return found;
}
#endif
}  // namespace

QSize pixel_exact_icon_size(QSize size, qreal dpr) {
  const auto snap = [dpr](int extent) {
    for (const int delta : {0, -1, 1, -2, 2}) {
      const qreal device = (extent + delta) * dpr;
      if (extent + delta > 0 && std::abs(device - std::round(device)) < 1e-3) return extent + delta;
    }
    return extent;
  };
  return {snap(size.width()), snap(size.height())};
}

LucideChevronStyle::LucideChevronStyle(QStyle* base)
  : QProxyStyle(base) {}

int LucideChevronStyle::styleHint(StyleHint hint, const QStyleOption* option, const QWidget* widget,
              QStyleHintReturn* data) const {
  if (hint == SH_ComboBox_Popup) return false; // Bounded lists with a real scrollbar.
  // No platform icon-theme glyphs (such as a green-arrow OK) on dialog buttons.
  if (hint == SH_DialogButtonBox_ButtonsHaveIcons) return false;
  // Submenus open in half the base style's hover delay (Fusion: 225 ms).
  if (hint == SH_Menu_SubMenuPopupDelay) return QProxyStyle::styleHint(hint, option, widget, data) / 2;
  // The wheel scrolls a scrollable panel under an unfocused dropdown; a focused one steps its value.
  if (hint == SH_ComboBox_AllowWheelScrolling && widget && !widget->hasFocus() && panel_scrolls_under(widget))
    return false;
#ifdef Q_OS_WIN
  // With Windows' "underline access keys" setting off, the Windows style underlines a menu's shortcut
  // letters only while its window's menu bar is in keyboard mode. It finds that menu bar by searching
  // the active window's widget tree, once for every item it paints: above the workspace a long menu
  // drew over 100 ms after its window and shadow appeared. Given the menu bar itself, the style reads
  // the same keyboard state without searching. A window without a menu bar has no such state.
  if (hint == SH_UnderlineShortcut && qobject_cast<const QMenu*>(widget)) {
    if (auto* window = QApplication::activeWindow(); window && window != widget)
      return QProxyStyle::styleHint(hint, option, menu_bar_below(window), data);
  }
#endif
  return QProxyStyle::styleHint(hint, option, widget, data);
}

QSize LucideChevronStyle::sizeFromContents(ContentsType type, const QStyleOption* option, const QSize& size,
                                           const QWidget* widget) const {
  QSize result = QProxyStyle::sizeFromContents(type, option, size, widget);
  // The header gives the menu bar a fixed height. Qt's Windows 11 style makes every menu-bar item 32 px
  // tall, and QMenuBar moves each item taller than the bar into its overflow button, which hid every
  // menu. Items keep the base style's width and fill the bar's height instead.
  if (type == CT_MenuBarItem && widget && qobject_cast<const QMenuBar*>(widget)) {
    const int inset = pixelMetric(PM_MenuBarPanelWidth, nullptr, widget) +
                      pixelMetric(PM_MenuBarVMargin, nullptr, widget);
    const int available = widget->height() - 2 * inset;
    if (available > 0 && result.height() > available) result.setHeight(available);
  }
  return result;
}

void LucideChevronStyle::polish(QWidget* widget) {
  QProxyStyle::polish(widget);
  align_form_labels(widget);
  // Wheel input over a dropdown or numeric field in a scrollable panel never focuses or edits it unless
  // it already has keyboard focus: the wheel scrolls the panel (styleHint above, eventFilter below).
  // Qt's WheelFocus would focus it first, so the filter grants that focus only outside such panels.
  if ((qobject_cast<QComboBox*>(widget) || qobject_cast<QAbstractSpinBox*>(widget))) {
    if (widget->focusPolicy() == Qt::WheelFocus) {
      widget->setFocusPolicy(Qt::StrongFocus);
      widget->setProperty("vectoWheelFocus", true);
    }
    widget->installEventFilter(this);
  }
  if (auto* combo = qobject_cast<QComboBox*>(widget);
      combo && !combo->findChild<QWidget*>(QStringLiteral("vectoComboChevron"),
                                          Qt::FindDirectChildrenOnly)) {
    new ComboBoxChevron(combo);
  }
}

bool LucideChevronStyle::eventFilter(QObject* watched, QEvent* event) {
  if (event->type() == QEvent::Wheel && (qobject_cast<QAbstractSpinBox*>(watched) || qobject_cast<QComboBox*>(watched))) {
    auto* widget = static_cast<QWidget*>(watched);
    if (!widget->hasFocus()) {
      // Unaccepted, the wheel event propagates to the parent (the scroll area) instead.
      if (panel_scrolls_under(widget)) { event->ignore(); return true; }
      // Elsewhere the standard wheel behaviour stays: the wheel focuses the control and steps it.
      if (widget->property("vectoWheelFocus").toBool() && widget->focusPolicy() == Qt::StrongFocus)
        widget->setFocus(Qt::MouseFocusReason);
    }
  }
  return QProxyStyle::eventFilter(watched, event);
}

void LucideChevronStyle::drawPrimitive(PrimitiveElement element, const QStyleOption* option,
                   QPainter* painter, const QWidget* widget) const {
  // Focus is a shared background treatment, never another frame inside or
  // around a control. Keep focus policy and keyboard activation unchanged.
  if (element == PE_FrameFocusRect) return;
  if (element == PE_IndicatorCheckBox || element == PE_IndicatorRadioButton || element == PE_IndicatorItemViewItemCheck ||
      element == PE_IndicatorMenuCheckMark) {
    const bool radio = element == PE_IndicatorRadioButton;
    const bool enabled = option->state.testFlag(State_Enabled);
    const bool hovered = option->state.testFlag(State_MouseOver);
    const bool checked = option->state.testFlag(State_On);
    const bool mixed = option->state.testFlag(State_NoChange);
    const qreal side = std::min(option->rect.width(), option->rect.height());
    // Segmented text checkboxes deliberately reserve no indicator area.
    if (side <= 2.0) return;
    QRectF box(option->rect.x() + (option->rect.width() - side) * 0.5,
               option->rect.y() + (option->rect.height() - side) * 0.5, side, side);
    box.adjust(1.0, 1.0, -1.0, -1.0);
    const QColor accent = theme_color(QColor(enabled ? QStringLiteral("#E48A3A")
                                                     : QStringLiteral("#765638")), widget);
    const QColor ink = enabled ? theme_ink_color(QColor("#E48A3A"), widget) : accent;
    const QColor border = checked || mixed ? ink : theme_color(QColor(
        enabled && hovered ? QStringLiteral("#858980") : QStringLiteral("#62655F")), widget);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setPen(QPen(control_border_color(border, widget), 1.2));
    painter->setBrush(theme_color(QColor(enabled ? QStringLiteral("#121310")
                                                : QStringLiteral("#181916")), widget));
    if (radio) painter->drawEllipse(box);
    else painter->drawRoundedRect(box, ui_corner_radius(2.5, widget), ui_corner_radius(2.5, widget));
    if (radio && checked) {
      painter->setPen(Qt::NoPen); painter->setBrush(ink);
      const auto inset = box.width() * .28;
      painter->drawEllipse(box.adjusted(inset, inset, -inset, -inset));
    } else if (checked || mixed) {
      // Proxy widgets and direct graph drawing can scale the painter in addition
      // to the device DPR. Rasterize the shared glyph at its actual device size.
      const auto device = painter->deviceTransform();
      const qreal ratio = std::max(std::hypot(device.m11(), device.m12()), std::hypot(device.m21(), device.m22()));
      painter->drawPixmap(box.toRect(), ui_icon_pixmap(
          checked ? QStringView(u"check") : QStringView(u"minus"), box.size().toSize(),
          ink.name().toLatin1(), ratio));
    }
    painter->restore();
    return;
  }
  QStringView icon;
  switch (element) {
    case PE_IndicatorArrowUp: icon = u"chevron-up"; break;
    case PE_IndicatorArrowDown: icon = u"chevron-down"; break;
    case PE_IndicatorArrowLeft: icon = u"chevron-left"; break;
    case PE_IndicatorArrowRight: icon = u"chevron-right"; break;
    default:
      QProxyStyle::drawPrimitive(element, option, painter, widget);
      return;
  }
  const qreal dpr = painter->device()->devicePixelRatioF();
  const int side = pixel_exact_icon_size(
      QSize(1, 1) * std::clamp(std::min(option->rect.width(), option->rect.height()), 10, 20), dpr).width();
  const QColor color = option->palette.color(
      option->state.testFlag(State_Enabled) ? QPalette::Active : QPalette::Disabled,
      QPalette::WindowText);
  const QRect bounds(option->rect.center() - QPoint(side / 2, side / 2), QSize(side, side));
  painter->drawPixmap(bounds, ui_icon_pixmap(icon, bounds.size(), color.name().toLatin1(), dpr));
}

void set_icon_button(QAbstractButton *button, QStringView icon,
                            QString tooltip, QSize icon_size,
                            bool tool_rail) {
  auto state_address = button->property("vectoIconButtonState").value<quintptr>();
  auto *state = reinterpret_cast<IconButtonState *>(state_address);
  if (!state) {
    state = new IconButtonState(button);
    button->setProperty("vectoIconButtonState",
                        QVariant::fromValue(reinterpret_cast<quintptr>(state)));
  }
  button->setProperty("toolRailButton", tool_rail);
  button->setIconSize(icon_size);
  state->configure(icon, icon_size);  // Snaps the size to whole device pixels.
  button->setText({});
  button->setToolTip(tooltip);
  button->setAccessibleName(std::move(tooltip));
  button->setProperty("iconButton", true);
}

}  // namespace vecto::ui::windows
