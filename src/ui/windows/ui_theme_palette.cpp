#include "ui_theme_palette.hpp"
#include "ui_theme.hpp"
#include "ui_canvas_theme.hpp"
#include <QtCore/QRegularExpression>
#include <QtWidgets/QWidget>
#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {
constexpr std::array<float, 11> stops{0.f, .09f, .125f, .16f, .21f, .28f, .40f, .60f, .80f, .94f, 1.f};
constexpr std::array roles{QPalette::Shadow, QPalette::Base, QPalette::Window,
    QPalette::AlternateBase, QPalette::Button, QPalette::Mid, QPalette::Dark,
    QPalette::Light, QPalette::Text, QPalette::HighlightedText, QPalette::BrightText,
    QPalette::Highlight, QPalette::LinkVisited, QPalette::Link};
constexpr std::array names{"shadow", "base", "window", "alternate-base", "button", "mid",
    "dark", "light", "text", "highlighted-text", "bright-text", "highlight", "link-visited", "link"};

int color_role(QColor color) {
  if (!color.isValid()) return -1;
  const auto lightness = color.lightnessF();
  const int hue = color.hslHue();
  if (hue >= 15 && hue <= 50 && color.hslSaturationF() >= .22f && lightness < .82f)
    return lightness < .27f ? 11 : lightness < .4f ? 12 : 13;
  if (color.hslSaturationF() > .3f && (hue < 15 || hue > 50)) return -1;
  return static_cast<int>(std::min_element(stops.begin(), stops.end(),
      [lightness](float a, float b) { return std::abs(a - lightness) < std::abs(b - lightness); }) - stops.begin());
}
QColor qt_color(const core::Color& value) {
  return QColor::fromRgbF(float(value.red), float(value.green), float(value.blue));
}
}  // namespace

UiThemePalette builtin_theme_palette(UiTheme theme) {
  UiThemePalette result;
  result.base = theme;
  for (std::size_t i = 0; i < stops.size(); ++i)
    result.colors[i] = theme_color(QColor::fromRgbF(stops[i], stops[i], stops[i]), theme);
  result.colors[11] = theme_color(QColor("#443628"), theme);
  result.colors[12] = theme_color(QColor("#705035"), theme);
  result.colors[13] = theme_color(QColor("#DFAD78"), theme);
  const auto canvas = canvas_background_palette(theme);
  std::size_t index = 14;
  for (const auto* pair : {&canvas.workspace, &canvas.grid,
                           &canvas.checker_light, &canvas.checker_dark})
    for (const auto& color : *pair) result.colors[index++] = qt_color(color);
  result.borderless = is_borderless_theme(theme);
  result.rounding = preset_rounding_percent(theme);
  // Theme files and the hex editor use opaque 8-bit RGB values.
  result.colors[static_cast<std::size_t>(ThemeColorRole::Gutter)] = QColor(workspace_gutter_color(theme).name());
  return result;
}

QColor palette_gutter_color(const UiThemePalette& theme) {
  return theme.color(ThemeColorRole::Gutter);
}

QPalette widget_theme_palette(const UiThemePalette& theme) {
  QPalette result;
  for (auto group : {QPalette::Active, QPalette::Inactive, QPalette::Disabled}) {
    for (std::size_t i = 0; i < roles.size(); ++i) result.setColor(group, roles[i], theme.colors[i]);
    const auto text = theme.color(group == QPalette::Disabled ? ThemeColorRole::Muted : ThemeColorRole::Text);
    for (auto role : {QPalette::WindowText, QPalette::ButtonText, QPalette::ToolTipText}) result.setColor(group, role, text);
    result.setColor(group, QPalette::ToolTipBase, theme.color(ThemeColorRole::Raised));
    result.setColor(group, QPalette::PlaceholderText, theme.color(ThemeColorRole::SecondaryText));
    result.setColor(group, QPalette::Accent, theme.color(ThemeColorRole::Accent));
    result.setColor(group, QPalette::Midlight, palette_gutter_color(theme));
  }
  return result;
}

QColor palette_theme_color(QColor canonical, const UiThemePalette& theme) {
  const auto role = color_role(canonical);
  if (role < 0) return canonical;
  auto result = theme.colors[static_cast<std::size_t>(role)];
  result.setAlphaF(canonical.alphaF());
  return result;
}

QString palette_theme_style(QString canonical) {
  static const QRegularExpression colors(QStringLiteral("#[0-9A-Fa-f]{6}(?![0-9A-Fa-f])"));
  auto matches = colors.globalMatch(canonical);
  QString result;
  qsizetype start = 0;
  while (matches.hasNext()) {
    const auto match = matches.next();
    result += canonical.mid(start, match.capturedStart() - start);
    const auto role = color_role(QColor(match.captured()));
    result += role < 0 ? match.captured() : QStringLiteral("palette(%1)").arg(QLatin1String(names[static_cast<std::size_t>(role)]));
    start = match.capturedEnd();
  }
  return result + canonical.mid(start);
}

const QWidget* theme_preview_root(const QWidget* widget) {
  for (; widget; widget = widget->parentWidget())
    if (widget->property("_vectoPreviewTheme").isValid()) return widget;
  return nullptr;
}

QString resolve_palette_theme_style(QString compiled, const UiThemePalette& palette) {
  for (std::size_t i = 0; i < names.size(); ++i)
    compiled.replace(QStringLiteral("palette(%1)").arg(QLatin1String(names[i])), palette.colors[i].name());
  compiled.replace(QStringLiteral("palette(midlight)"), palette_gutter_color(palette).name());
  return compiled;
}

UiTheme effective_ui_theme(const QWidget* widget) {
  if (const auto* root = theme_preview_root(widget))
    return static_cast<UiTheme>(root->property("_vectoPreviewTheme").toInt());
  return ui_theme();
}
}  // namespace vecto::ui::windows
