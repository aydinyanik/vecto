#include "ui_canvas_theme.hpp"
#include "ui_theme.hpp"
#include "ui_theme_colors.hpp"
#include "ui_theme_store.hpp"

#include <QtGui/QColor>

#include <algorithm>
#include <cmath>

namespace vecto::ui::windows {
namespace {
constexpr core::Color rgb(unsigned value) {
  return {value >> 16, (value >> 8) & 255, value & 255, 255};
}

// View-control pucks are UI chrome: map the canonical Dark colors through the
// shared theme translation, which keeps their alpha.
core::Color themed_chrome(const core::Color& dark) {
  const auto byte = [](double value) { return static_cast<int>(std::lround(value * 255.0)); };
  const auto color = theme_color(QColor(byte(dark.red), byte(dark.green), byte(dark.blue),
                                        byte(dark.alpha)));
  return {color.red(), color.green(), color.blue(), color.alpha()};
}

// Tracking markers sit on arbitrary footage, not on interface surfaces: every theme
// uses Dark's halo design (a dark contrast stroke under a bright marker). Hues stay
// theme-driven; only lightness is constrained so the pair contrasts on any texture.
core::Color with_lightness(const core::Color& color, float low, float high) {
  auto value = QColor::fromRgbF(float(color.red), float(color.green), float(color.blue), float(color.alpha));
  value = QColor::fromHslF(value.hslHueF(), value.hslSaturationF(), std::clamp(value.lightnessF(), low, high), value.alphaF()).toRgb();
  return {value.red(), value.green(), value.blue(), value.alpha()};
}

}  // namespace

renderer::CanvasBackgroundPalette canvas_background_palette(UiTheme theme) {
  // Both workspace tones and both transparency grids belong to the chosen
  // palette. Explicit white/black transparency previews remain color references.
  switch (theme) {
    case UiTheme::Light:
      return {{{rgb(0xE6DED2), rgb(0xF3EEE5)}}, {{rgb(0x685546), rgb(0x685546)}},
              {{rgb(0xFFFCF6), rgb(0xEBE3D7)}}, {{rgb(0xDED4C5), rgb(0xCFC2AF)}}};
    case UiTheme::Midnight:
      return {{{rgb(0x1D2230), rgb(0x2E3446)}}, {{rgb(0x9CB3DB), rgb(0xA8BDDF)}},
              {{rgb(0xD7E3FA), rgb(0xBECEEA)}}, {{rgb(0x262C3D), rgb(0x343C52)}}};
    case UiTheme::Ocean:
      return {{{rgb(0x16282E), rgb(0x243A41)}}, {{rgb(0x87BCCC), rgb(0x9EE1E1)}},
              {{rgb(0xDEEFF0), rgb(0xBCD9DE)}}, {{rgb(0x1E343B), rgb(0x2A464E)}}};
    case UiTheme::Orchid:
      return {{{rgb(0x271C32), rgb(0x382A47)}}, {{rgb(0xBBA1D6), rgb(0xC8ABDF)}},
              {{rgb(0xF1E5F9), rgb(0xDBCCE8)}}, {{rgb(0x322540), rgb(0x443355)}}};
    case UiTheme::Sky:
      return {{{rgb(0xBAD6ED), rgb(0xE4F2FE)}}, {{rgb(0x406F96), rgb(0x406F96)}},
              {{rgb(0xF6FBFF), rgb(0xDDEDFC)}}, {{rgb(0xC8DFF2), rgb(0xAACBE6)}}};
    case UiTheme::Slate:
      return {{{rgb(0x292929), rgb(0x646464)}}, {{rgb(0xC5C5C5), rgb(0xEBEBEB)}},
              {{rgb(0xEAEAEA), rgb(0xC1C1C1)}}, {{rgb(0x494949), rgb(0x686868)}}};
    case UiTheme::NeutralDark:
      return {{{rgb(0x282828), rgb(0x3D3D3D)}}, {{rgb(0xB3B3B3), rgb(0xCCCCCC)}},
              {{rgb(0xD9D9D9), rgb(0xB3B3B3)}}, {{rgb(0x333333), rgb(0x454545)}}};
    case UiTheme::LatteAmber:
      return {{{rgb(0xD0D5DE), rgb(0xD0D5DE)}}, {{rgb(0x4C4F69), rgb(0x7C7F93)}},
              {{rgb(0xE1E5ED), rgb(0xDCE0E8)}}, {{rgb(0xDCE0E8), rgb(0xCCD0DA)}}};
    case UiTheme::Dark: return {};
    case UiTheme::Custom: {
      renderer::CanvasBackgroundPalette result;
      std::size_t index = 14;
      for (auto* pair : {&result.workspace, &result.grid,
                         &result.checker_light, &result.checker_dark}) {
        for (auto& color : *pair) {
          const auto& value = active_custom_ui_theme().palette.colors[index++];
          color = {value.red(), value.green(), value.blue(), 255};
        }
      }
      return result;
    }
  }
  return {};
}

renderer::CanvasBackgroundPalette canvas_theme_palette() {
  auto palette = canvas_background_palette(ui_theme());
  const renderer::CanvasBackgroundPalette dark;
  palette.view_control = themed_chrome(dark.view_control);
  palette.view_control_active = themed_chrome(dark.view_control_active);
  palette.view_control_engaged = themed_chrome(dark.view_control_engaged);
  palette.view_control_icon = themed_chrome(dark.view_control_icon);
  palette.catcher_outline = themed_chrome(dark.catcher_outline);
  palette.catcher_outline_selected = themed_chrome(dark.catcher_outline_selected);
  palette.light_outline = themed_chrome(dark.light_outline);
  palette.light_outline_selected = themed_chrome(dark.light_outline_selected);
  palette.camera_gizmo = themed_chrome(dark.camera_gizmo);
  palette.camera_gizmo_selected = themed_chrome(dark.camera_gizmo_selected);
  palette.audio_waveform = themed_chrome(dark.audio_waveform);
  palette.audio_waveform_selected = themed_chrome(dark.audio_waveform_selected);
  palette.audio_playhead = themed_chrome(dark.audio_playhead);
  palette.audio_seam = themed_chrome(dark.audio_seam);
  palette.audio_clip = themed_chrome(dark.audio_clip);
  palette.audio_handle = themed_chrome(dark.audio_handle);
  const auto backing = themed_chrome(dark.tracking_backing);
  // Light palettes map the dark halo to paper; use the palette's darkest ink instead.
  const bool paper = QColor::fromRgbF(float(backing.red), float(backing.green), float(backing.blue)).lightnessF() > .5f;
  palette.tracking_backing = with_lightness(paper ? themed_chrome({245, 245, 245, 255}) : backing, 0.f, .14f);
  palette.tracking_point = with_lightness(themed_chrome(dark.tracking_point), .58f, .82f);
  palette.tracking_lost = with_lightness(themed_chrome(dark.tracking_lost), .62f, .85f);
  palette.tracking_older = with_lightness(themed_chrome(dark.tracking_older), .66f, .88f);
  // The solve's error bands (solve_good, solve_warning, solve_high) keep their status colours in
  // every theme: routing them through the theme mapping turned the warning band into each theme's
  // accent, the colour of the point-track markers (T3a-2 review M1).
  // Icons on the engaged accent keep their light stroke for contrast.
  return palette;
}

}  // namespace vecto::ui::windows
