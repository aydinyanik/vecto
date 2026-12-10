#pragma once

#include <QtCore/QMetaType>
#include <QtCore/QString>
#include <QtGui/QColor>
#include <QtGui/QPalette>
#include <array>

class QWidget;

namespace vecto::ui::windows {
enum class UiTheme;

// The tonal roles are shared by stylesheet chrome and custom-painted controls.
// Canvas roles describe editor chrome only, never document or artwork colors.
enum class ThemeColorRole {
  Rail, Input, Surface, Raised, Border, StrongBorder, Muted, SecondaryText,
  Text, BrightText, White, Selection, SelectionHover, Accent,
  Workspace, WorkspaceAlternate, Outline, OutlineAlternate,
  LightChecker, LightCheckerAlternate, DarkChecker, DarkCheckerAlternate, Gutter, Count
};
struct ThemeRoleInfo { const char* id; const char* name; const char* group; };
inline constexpr std::array theme_color_roles{
    ThemeRoleInfo{"rail", "Recessed / scrollbar rail", "Surfaces"},
    ThemeRoleInfo{"input", "Inputs and tree background", "Surfaces"},
    ThemeRoleInfo{"surface", "Panel background", "Surfaces"},
    ThemeRoleInfo{"raised", "Raised / hovered surfaces", "Surfaces"},
    ThemeRoleInfo{"border", "Borders and dividers", "Surfaces"},
    ThemeRoleInfo{"strong-border", "Strong borders", "Surfaces"},
    ThemeRoleInfo{"muted", "Disabled text / scrollbar thumb", "Text"},
    ThemeRoleInfo{"secondary-text", "Secondary text", "Text"},
    ThemeRoleInfo{"text", "Primary text and icons", "Text"},
    ThemeRoleInfo{"bright-text", "Bright / selected text", "Text"},
    ThemeRoleInfo{"white", "Highest tonal highlight", "Text"},
    ThemeRoleInfo{"selection", "Selection background", "Interaction"},
    ThemeRoleInfo{"selection-hover", "Hovered selection", "Interaction"},
    ThemeRoleInfo{"accent", "Accent / focus", "Interaction"},
    ThemeRoleInfo{"workspace", "Workspace", "Canvas chrome"},
    ThemeRoleInfo{"workspace-alternate", "Workspace alternate", "Canvas chrome"},
    ThemeRoleInfo{"outline", "Artboard outline", "Canvas chrome"},
    ThemeRoleInfo{"outline-alternate", "Outline alternate", "Canvas chrome"},
    ThemeRoleInfo{"light-checker", "Light transparency grid", "Canvas chrome"},
    ThemeRoleInfo{"light-checker-alternate", "Light grid alternate", "Canvas chrome"},
    ThemeRoleInfo{"dark-checker", "Dark transparency grid", "Canvas chrome"},
    ThemeRoleInfo{"dark-checker-alternate", "Dark grid alternate", "Canvas chrome"},
    ThemeRoleInfo{"gutter", "Panel gutters", "Surfaces"}};

struct UiThemePalette {
  std::array<QColor, static_cast<std::size_t>(ThemeColorRole::Count)> colors;
  bool borderless{};
  // Corner rounding in percent of the canonical Dark radii (100 = unchanged).
  int rounding{100};
  // Inherited shell treatment follows the preset even after making a custom copy.
  UiTheme base{};
  const QColor& color(ThemeColorRole role) const { return colors[static_cast<std::size_t>(role)]; }
  bool operator==(const UiThemePalette&) const = default;
};

UiThemePalette builtin_theme_palette(UiTheme theme);
QPalette widget_theme_palette(const UiThemePalette& theme);
QColor palette_gutter_color(const UiThemePalette& theme);
QColor palette_theme_color(QColor canonical, const UiThemePalette& theme);
QString palette_theme_style(QString canonical);
QString resolve_palette_theme_style(QString compiled, const UiThemePalette& palette);
UiTheme effective_ui_theme(const QWidget* widget);
const QWidget* theme_preview_root(const QWidget* widget);
void set_theme_preview(QWidget& root, UiTheme theme, const UiThemePalette& palette);

}  // namespace vecto::ui::windows

Q_DECLARE_METATYPE(vecto::ui::windows::UiThemePalette)
