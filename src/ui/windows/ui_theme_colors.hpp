#pragma once

class QWidget;

#include <QtCore/QRegularExpression>
#include <QtGui/QColor>

namespace vecto::ui::windows {

enum class UiTheme;

// Translate UI chrome colors only; never use these on authored artwork colors.
// Dark keeps the original colors, other themes use their own tonal palette.
QColor theme_color(QColor color);
QColor theme_color(QColor color, UiTheme theme);
QColor theme_color(QColor color, const QWidget* widget);
// Accent and dark control glyphs use primary ink on Latte Amber's light surfaces.
QColor theme_ink_color(QColor color, const QWidget* widget = nullptr);
// The shell's gaps between panels, including custom-painted header corners.
QColor workspace_gutter_color();
QColor workspace_gutter_color(UiTheme theme);
// Hide decorative control outlines in borderless themes. Pass a theme-mapped color.
QColor control_border_color(QColor color, const QWidget* widget = nullptr);
QString theme_style(QString style);
QString theme_style(QString style, UiTheme theme);

// Corner rounding, in percent of the canonical radii every style is authored with.
inline constexpr int min_rounding_percent = 0;
inline constexpr int max_rounding_percent = 200;
int preset_rounding_percent(UiTheme theme);
// The active (or previewed) theme's rounding for this widget.
int ui_rounding_percent(const QWidget* widget = nullptr);
// Scale a canonical corner radius for custom-painted interface chrome.
qreal ui_corner_radius(qreal radius, const QWidget* widget = nullptr);
// Scale every px value in border radius declarations of a stylesheet.
QString scale_style_radii(QString style, int percent);

// Dark's original 85% desaturation, then the active palette for custom painters.
QColor neutral_theme_color(QColor color);
QColor neutral_theme_color(QColor color, const QWidget* widget);

// Keep stylesheet sources in canonical Dark colors for lossless theme switching.
QString neutral_theme_style(QString style);

}  // namespace vecto::ui::windows
