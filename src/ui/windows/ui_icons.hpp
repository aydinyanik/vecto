#pragma once
#include "ui_theme_colors.hpp"
#include "dropdown_scroll_control.hpp"
#include "ui_form_alignment.hpp"

#include <QtCore/QEvent>
#include <QtCore/QTimer>
#include <QtGui/QGuiApplication>
#include <QtGui/QIcon>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QPixmap>
#include <QtGui/QScreen>
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QAbstractSpinBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QProxyStyle>
#include <QtWidgets/QStyleOption>

#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {

inline constexpr QSize kIconButtonSize{23, 23};
inline constexpr QSize kToolRailIconSize{25, 25};
// Tool flyout menus and the shape catalog.
inline constexpr QSize kFlyoutIconSize{22, 22};

// Original Lucide SVGs use the supplied tint; authored multi-color rail SVGs
// retain their colors. Null when no SVG exists for the name.
QPixmap ui_icon_pixmap(QStringView name, QSize size, QByteArray color, qreal dpr);

// Fractional display scales give some logical icon sizes no whole device size
// (23 px at 1.5x is 34.5), and Qt then resamples the crisp raster into it. Returns
// the nearest size within two logical pixels, smaller first, that maps 1:1.
QSize pixel_exact_icon_size(QSize size, qreal dpr);

QIcon ui_icon(QStringView name, QSize size = {20, 20},
                      QByteArray color = QByteArrayLiteral("#CCCCCC"),
                      qreal dpr = 1.0);

// Neutral UI sample strokes: black in light themes, original ink in darker themes.
// Retains coverage/opacity; do not use for authored-color artwork previews.
QIcon ui_preview_icon(QPixmap source);

#include "ui_dropdown_chrome.inc"

class LucideChevronStyle final : public QProxyStyle {
 public:
  explicit LucideChevronStyle(QStyle* base = nullptr);

  int styleHint(StyleHint hint, const QStyleOption* option = nullptr, const QWidget* widget = nullptr,
                QStyleHintReturn* data = nullptr) const override;

  QSize sizeFromContents(ContentsType type, const QStyleOption* option, const QSize& size,
                         const QWidget* widget = nullptr) const override;

  using QProxyStyle::polish;
  void polish(QWidget* widget) override;
  bool eventFilter(QObject* watched, QEvent* event) override;

  void drawPrimitive(PrimitiveElement element, const QStyleOption* option,
                     QPainter* painter, const QWidget* widget = nullptr) const override;
};

#include "ui_icon_button_state.inc"

void set_icon_button(QAbstractButton *button, QStringView icon,
                            QString tooltip, QSize icon_size = kIconButtonSize,
                            bool tool_rail = false);

} // namespace vecto::ui::windows
