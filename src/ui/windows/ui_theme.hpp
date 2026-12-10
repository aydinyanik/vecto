#pragma once

#include "ui_theme_colors.hpp"

#include <QtCore/QString>
#include <QtGui/QPalette>
#include <QtWidgets/QScrollBar>
#include <QtWidgets/QWidget>
#include <array>

namespace vecto::ui::windows {

enum class UiTheme {
  Dark, Light, Midnight, Ocean, Orchid, Sky, Slate, NeutralDark, LatteAmber, Custom
};

bool is_light_theme(UiTheme theme);
// Built-in dark themes other than Dark hide decorative control outlines;
// Custom uses its palette flag.
bool is_borderless_theme(UiTheme theme);

struct UiThemeOption {
  UiTheme theme;
  const char* id;
  const char* name;
};

// Display order for theme lists; look options up by theme with ui_theme_option().
inline constexpr std::array ui_themes{
    UiThemeOption{UiTheme::NeutralDark, "neutral-dark", "Neutral Dark"},
    UiThemeOption{UiTheme::LatteAmber, "latte-amber", "Latte Amber"},
    UiThemeOption{UiTheme::Slate, "slate", "Slate"},
    UiThemeOption{UiTheme::Dark, "dark", "Dark"},
    UiThemeOption{UiTheme::Light, "light", "Light"},
    UiThemeOption{UiTheme::Midnight, "midnight", "Midnight"},
    UiThemeOption{UiTheme::Ocean, "ocean", "Ocean"},
    UiThemeOption{UiTheme::Orchid, "orchid", "Orchid"},
    UiThemeOption{UiTheme::Sky, "sky", "Sky"}};

// The built-in option for a theme; Custom has none and returns the first entry.
constexpr const UiThemeOption& ui_theme_option(UiTheme theme) {
  for (const auto& option : ui_themes)
    if (option.theme == theme) return option;
  return ui_themes.front();
}

UiTheme ui_theme();
void initialize_ui_theme();
bool set_ui_theme(UiTheme theme);
// Sets a widget-local sheet (authored in the Dark palette) already compiled for
// every theme. Qt repolishes the whole subtree when a sheet changes after any
// descendant was polished, so a container calls this before building children
// instead of leaving the compilation to the theme adapter at its first polish.
void set_themed_style_sheet(QWidget& widget, const QString& source);
// Offscreen style probes never receive Show; explicitly theme their whole subtree.
void refresh_themed_widget(QWidget& widget);

QString attribute_divider_theme();

// Standard application scrollbars mirror the provided rounded reference with
// its colors swapped in Dark: a black rail and neutral #656565 thumb. The theme
// adapter supplies matching colors for other palettes. Keep both axes below 15 px.
QString standard_scrollbar_theme();

QString thin_appearance_scrollbar_theme();
// Shared Render Settings / Print tab and group presentation.
QString render_settings_theme();

void install_scrollbar_hover_cursors(QWidget& root);

QPalette product_palette();

QString product_theme();

}  // namespace vecto::ui::windows
