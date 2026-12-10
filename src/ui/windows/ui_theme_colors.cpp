#include "ui_theme_colors.hpp"
#include "ui_theme.hpp"
#include "ui_theme_store.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace vecto::ui::windows {
namespace {

QColor dark_color(QColor color) {
  const int hue = color.hslHue();
  if (hue >= 15 && hue <= 50) return color;
  return QColor::fromHslF(color.hslHueF(), color.hslSaturationF() * .15f,
                         color.lightnessF(), color.alphaF());
}

struct ThemeColors {
  std::array<const char*, 11> tones;
  const char* selection;
  const char* selection_hover;
  const char* accent;
};

const ThemeColors& colors_for(UiTheme theme) {
  // Each palette owns its surfaces rather than inheriting Dark's desaturation.
  // Light uses warm paper; Sky uses baby blue; Slate uses graphite pro-tool grays.
  static const ThemeColors light{{"#E9E2D8", "#FFFFFF", "#F8F5EF", "#F0EAE1",
      "#E8DFD3", "#C8B9A7", "#857565", "#62574C", "#34302C", "#211D1A", "#171411"},
      "#F3DED3", "#EBCBBB", "#A84428"};
  // Midnight, Ocean and Orchid keep a restrained hue in their surfaces and
  // save full saturation for selections and accents. Their Muted tone (index 6,
  // disabled text) stays light enough to read on the panel surfaces.
  static const ThemeColors midnight{{"#0B0D14", "#12151F", "#171B27", "#1D2230",
      "#262C3D", "#343C52", "#5A6584", "#8790AD", "#C3CADF", "#E6EAF5", "#FFFFFF"},
      "#2B3A6B", "#364A85", "#8EA8FF"};
  static const ThemeColors ocean{{"#081114", "#0D181C", "#112025", "#16282E",
      "#1E343B", "#2A464E", "#517983", "#7FA3AA", "#BED7DB", "#E3F1F3", "#FFFFFF"},
      "#124B4D", "#186262", "#4FD8C4"};
  static const ThemeColors orchid{{"#110C16", "#18111F", "#1F1628", "#271C32",
      "#322540", "#443355", "#6E5A83", "#9C8BB0", "#D2C6E0", "#EDE6F5", "#FFFFFF"},
      "#4A2E69", "#5C3A82", "#D49CFF"};
  static const ThemeColors sky{{"#B7D3EE", "#F3FAFF", "#DCEEFF", "#CCE4FA",
      "#BAD7F1", "#86B4DD", "#567D9F", "#335D7F", "#193E5E", "#112D48", "#092039"},
      "#B5D8F6", "#9BC7ED", "#19598A"};
  static const ThemeColors slate{{"#0F0F0F", "#212121", "#2B2B2B", "#353535",
      "#414141", "#535353", "#747474", "#A3A3A3", "#D5D5D5", "#F0F0F0", "#FFFFFF"},
      "#1F4470", "#285790", "#62AEFF"};
  // Neutral Dark: charcoal chrome, muted blue selections and orange accents.
  static const ThemeColors neutral_dark{{"#1D1D1D", "#242424", "#303030", "#3D3D3D",
      "#4A4A4A", "#5D5D5D", "#808080", "#B3B3B3", "#E6E6E6", "#F2F2F2", "#FFFFFF"},
      "#355780", "#40638F", "#FA9E32"};
  // Exact flat UI colors sampled from the user's 1920 x 1080 reference screenshot:
  // panel (400,150), tree (1600,200), header (500,20), text/divider (400,240).
  // Replace its #E64553 selection with Vecto's existing #DFAD78 amber.
  static const ThemeColors latte_amber{{"#BCC0CC", "#E1E5ED", "#DCE0E8", "#CCD0DA",
      "#BCC0CC", "#7C7F93", "#7C7F93", "#03083C", "#03083C", "#03083C", "#03083C"},
      "#DFAD78", "#DFAD78", "#DFAD78"};
  switch (theme) {
    case UiTheme::Light: return light;
    case UiTheme::Ocean: return ocean;
    case UiTheme::Orchid: return orchid;
    case UiTheme::Sky: return sky;
    case UiTheme::Slate: return slate;
    case UiTheme::NeutralDark: return neutral_dark;
    case UiTheme::LatteAmber: return latte_amber;
    default: return midnight;
  }
}

QColor mix(QColor a, QColor b, float amount) {
  return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * amount,
                         a.greenF() + (b.greenF() - a.greenF()) * amount,
                         a.blueF() + (b.blueF() - a.blueF()) * amount);
}

template <typename Transform>
QString transform_style(QString style, Transform transform) {
  static const QRegularExpression colors(QStringLiteral("#[0-9A-Fa-f]{6}(?![0-9A-Fa-f])"));
  auto matches = colors.globalMatch(style);
  while (matches.hasNext()) {
    const auto match = matches.next();
    style.replace(match.capturedStart(), match.capturedLength(),
                  transform(QColor(match.captured())).name());
  }
  return style;
}

}  // namespace

static QColor color_for_theme(QColor color, UiTheme theme) {
  if (theme == UiTheme::Custom) return palette_theme_color(color, active_custom_ui_theme().palette);
  if (theme == UiTheme::Dark || !color.isValid()) return color;
  const auto& colors = colors_for(theme);
  const auto lightness = color.lightnessF();
  const int hue = color.hslHue();
  QColor result;
  if (hue >= 15 && hue <= 50 && color.hslSaturationF() >= .22f && lightness < .82f) {
    result = QColor(lightness < .27f ? colors.selection :
                    lightness < .4f ? colors.selection_hover : colors.accent);
  } else if (color.hslSaturationF() > .3f && (hue < 15 || hue > 50)) {
    // Status colors (errors, recording, success) keep their semantic meaning.
    return color;
  } else {
    static constexpr std::array<float, 11> stops{0.f, .09f, .125f, .16f, .21f,
                                               .28f, .40f, .60f, .80f, .94f, 1.f};
    if (theme == UiTheme::LatteAmber) {
      // Keep reference tones exact, including slightly tinted canonical surfaces.
      const auto nearest = std::min_element(stops.begin(), stops.end(),
          [lightness](float a, float b) { return std::abs(a - lightness) < std::abs(b - lightness); });
      result = QColor(colors.tones[static_cast<std::size_t>(nearest - stops.begin())]);
    } else {
      const auto upper = std::upper_bound(stops.begin(), stops.end(), lightness);
      const auto index = static_cast<std::size_t>(std::clamp(
          std::distance(stops.begin(), upper), std::ptrdiff_t{1}, std::ptrdiff_t{10}));
      const float amount = (lightness - stops[index - 1]) / (stops[index] - stops[index - 1]);
      result = mix(QColor(colors.tones[index - 1]), QColor(colors.tones[index]), amount);
    }
  }
  result.setAlphaF(color.alphaF());
  return result;
}

QString theme_style(QString style) {
  return theme_style(std::move(style), ui_theme());
}

QString theme_style(QString style, UiTheme theme) {
  if (theme == UiTheme::Custom) return palette_theme_style(std::move(style));
  return theme == UiTheme::Dark ? style : transform_style(std::move(style),
      [theme](QColor color) { return color_for_theme(color, theme); });
}

QColor theme_color(QColor color) { return color_for_theme(color, ui_theme()); }

QColor theme_color(QColor color, UiTheme theme) { return color_for_theme(color, theme); }

QColor workspace_gutter_color(UiTheme theme) {
  // Custom palettes can edit the gaps independently of their other surfaces.
  if (theme == UiTheme::Custom) return palette_gutter_color(active_custom_ui_theme().palette);
  // Neutral Dark lifts its gaps to a soft charcoal instead of near-black.
  if (theme == UiTheme::NeutralDark) return QColor("#2A2A2A");
  return theme_color(dark_color(QColor("#111417")), theme);
}

QColor workspace_gutter_color() { return workspace_gutter_color(ui_theme()); }

QColor theme_color(QColor color, const QWidget* widget) {
  if (const auto* root = theme_preview_root(widget)) {
    const auto theme = effective_ui_theme(root);
    if (theme == UiTheme::Custom)
      return palette_theme_color(color, root->property("_vectoPreviewPalette").value<UiThemePalette>());
    return color_for_theme(color, theme);
  }
  return theme_color(color);
}

QColor theme_ink_color(QColor color, const QWidget* widget) {
  auto base = effective_ui_theme(widget);
  if (base == UiTheme::Custom) {
    const auto* preview = theme_preview_root(widget);
    base = preview ? preview->property("_vectoPreviewPalette").value<UiThemePalette>().base
                   : active_custom_ui_theme().base;
  }
  const int hue = color.hslHue();
  const bool accent = hue >= 15 && hue <= 50 && color.hslSaturationF() >= .22f;
  if (base == UiTheme::LatteAmber && color.isValid() &&
      (accent || color.lightnessF() < .27f)) {
    auto ink = theme_color(QColor("#CCCCCC"), widget);
    ink.setAlphaF(color.alphaF());
    return ink;
  }
  return theme_color(color, widget);
}

int preset_rounding_percent(UiTheme theme) {
  // Sky's soft baby-blue look pairs with rounder controls.
  return theme == UiTheme::Sky ? 150 : 100;
}

int ui_rounding_percent(const QWidget* widget) {
  const auto* preview = theme_preview_root(widget);
  const auto theme = effective_ui_theme(widget);
  if (theme != UiTheme::Custom) return preset_rounding_percent(theme);
  return preview ? preview->property("_vectoPreviewPalette").value<UiThemePalette>().rounding
                 : active_custom_ui_theme().palette.rounding;
}

qreal ui_corner_radius(qreal radius, const QWidget* widget) {
  return radius * ui_rounding_percent(widget) / 100.0;
}

QString scale_style_radii(QString style, int percent) {
  if (percent == 100) return style;
  static const QRegularExpression declaration(QStringLiteral(
      R"(border(?:-(?:top|bottom)-(?:left|right))?-radius\s*:\s*([^;}]*))"));
  static const QRegularExpression length(QStringLiteral(R"((\d+(?:\.\d+)?)px)"));
  QString result;
  qsizetype start = 0;
  auto matches = declaration.globalMatch(style);
  while (matches.hasNext()) {
    const auto match = matches.next();
    result += style.mid(start, match.capturedStart(1) - start);
    auto value = match.captured(1);
    QString scaled;
    qsizetype value_start = 0;
    auto lengths = length.globalMatch(value);
    while (lengths.hasNext()) {
      const auto px = lengths.next();
      scaled += value.mid(value_start, px.capturedStart() - value_start);
      scaled += QString::number(std::lround(px.captured(1).toDouble() * percent / 100.0)) +
                QStringLiteral("px");
      value_start = px.capturedEnd();
    }
    result += scaled + value.mid(value_start);
    start = match.capturedEnd(1);
  }
  return result + style.mid(start);
}

bool is_borderless_theme(UiTheme theme) {
  // Dark keeps the canonical source styles, outlines included.
  return theme != UiTheme::Custom && theme != UiTheme::Dark && !is_light_theme(theme);
}

bool is_light_theme(UiTheme theme) {
  return theme == UiTheme::Light || theme == UiTheme::Sky || theme == UiTheme::LatteAmber ||
      (theme == UiTheme::Custom && active_custom_ui_theme().palette.color(ThemeColorRole::Surface).lightnessF() > .5f);
}

QColor control_border_color(QColor color, const QWidget* widget) {
  const auto theme = effective_ui_theme(widget);
  const auto* preview = theme_preview_root(widget);
  if (is_borderless_theme(theme) || (theme == UiTheme::Custom &&
      (preview ? preview->property("_vectoPreviewPalette").value<UiThemePalette>().borderless :
                 active_custom_ui_theme().palette.borderless))) color.setAlpha(0);
  return color;
}

QColor neutral_theme_color(QColor color) { return theme_color(dark_color(color)); }
QColor neutral_theme_color(QColor color, const QWidget* widget) { return theme_color(dark_color(color), widget); }

QString neutral_theme_style(QString style) { return transform_style(std::move(style), dark_color); }

}  // namespace vecto::ui::windows
