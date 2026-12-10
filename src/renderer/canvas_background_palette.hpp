#pragma once

#include "vecto/core/color.hpp"

#include <array>

namespace vecto::renderer {

// Display-only sRGB decoration, supplied by the UI. Never authored or exported.
struct CanvasBackgroundPalette {
  std::array<core::Color, 2> workspace{{{13, 13, 13, 255}, {224, 225, 223, 255}}};
  std::array<core::Color, 2> grid{{{255, 255, 255, 255}, {0, 0, 0, 255}}};
  std::array<core::Color, 2> checker_light{{{1.0, 1.0, 1.0, 1.0}, {.85, .85, .85, 1.0}}};
  std::array<core::Color, 2> checker_dark{{{.20, .20, .20, 1.0}, {.28, .28, .28, 1.0}}};
  // Canvas view-control pucks: rest, pressed/hovered and engaged toggle fills, then
  // icon strokes on rest/active pucks and on the engaged accent. Defaults are Dark.
  core::Color view_control{35, 38, 43, 170};
  core::Color view_control_active{76, 80, 86, 235};
  core::Color view_control_engaged{44, 106, 166, 235};
  core::Color view_control_icon{231, 234, 238, 255};
  core::Color view_control_engaged_icon{231, 234, 238, 255};
  // Shadow catcher outlines in the 2.5D view: unselected, then selected.
  core::Color catcher_outline{150, 160, 176, 200};
  core::Color catcher_outline_selected{94, 166, 255, 255};
  // Area light outlines and aim lines in the 2.5D view: unselected (a warm neutral that
  // follows each theme's tone ramp), then selected (the theme accent outside Dark).
  core::Color light_outline{198, 188, 168, 210};
  core::Color light_outline_selected{255, 190, 70, 255};
  // Camera gizmos (body and field-of-view frustum) in the 3-D view: unselected (a cool neutral
  // that follows each theme's tone ramp), then selected (the theme accent outside Dark).
  core::Color camera_gizmo{150, 205, 214, 215};
  core::Color camera_gizmo_selected{94, 166, 255, 255};
  // Point tracking marker, diagnostic states, and contrast backing.
  core::Color tracking_point{212, 134, 67, 255};
  core::Color tracking_lost{255, 114, 114, 255};
  core::Color tracking_older{206, 184, 232, 255}; // a light tint of the marker hue: valid, tracked before a later key
  core::Color tracking_backing{20, 22, 26, 255};
  // Camera solve point cloud by solve error: good, warning, high. Interface status colours with a
  // fixed meaning in every theme (never mapped to a theme's accent or selection): chosen to stay
  // distinct from each other and from every theme's marker, accent and selection colours, over the
  // dark contrast halo they are drawn on (the theme check in the tracking UI tests holds them to it).
  // A clip's waveform along a Curve Probe (unselected, selected), its playhead tick and the
  // closed-curve seam. Interface chrome: mapped through the theme like the view controls.
  // Same hue as the timeline's clip waveforms; edges get the tracking contrast backing.
  core::Color audio_waveform{91, 143, 192, 150};
  core::Color audio_waveform_selected{91, 143, 192, 215};
  core::Color audio_playhead{255, 190, 70, 255};
  core::Color audio_seam{200, 204, 210, 200};
  core::Color audio_clip{226, 83, 74, 235};  // waveform stretches above 0 dBFS
  core::Color audio_handle{231, 234, 238, 255};  // Start/End/Offset handles; the dragged one uses audio_playhead
  core::Color solve_good{118, 214, 92, 255};
  core::Color solve_warning{242, 220, 50, 255};
  core::Color solve_high{255, 84, 136, 255};
  // FX stage wipe line and its two rotation handles. They sit over artwork, not
  // interface chrome, so every theme keeps the same plain white and orange.
  core::Color fx_wipe_line{255, 255, 255, 255};
  core::Color fx_wipe_handle{255, 140, 0, 255};
  bool operator==(const CanvasBackgroundPalette&) const = default;
};

}  // namespace vecto::renderer
