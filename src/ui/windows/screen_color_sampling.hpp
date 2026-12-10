#pragma once
#include "vecto/application/color_sampling.hpp"
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/appearance.hpp"
#include <QtGui/qwindowdefs.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <QtWidgets/QApplication>
#include <QtGui/QScreen>
#include <QtGui/QCursor>
#include <QtGui/QPixmap>
#endif
#include <algorithm>
#include <functional>
#include <optional>
#include <vector>

namespace vecto::ui::windows {
using EffectInputProvider = std::function<std::vector<core::EffectSelection>()>;
#ifdef _WIN32
using ScreenPoint = POINT;
using ScreenCaptureHandle = HDC;
using ScreenWindowHandle = HWND;
inline auto screen_window_handle(WId id) { return reinterpret_cast<HWND>(id); }
inline auto acquire_screen_capture() { return GetDC(nullptr); }
inline void release_screen_capture(HDC dc) { ReleaseDC(nullptr, dc); }
inline bool screen_cursor_position(POINT* point) { return GetCursorPos(point); }
#else
struct ScreenPoint { int x{}, y{}; };
struct ScreenCapture;  // Desktop pixels for one sampling gesture.
using ScreenCaptureHandle = ScreenCapture*;
using ScreenWindowHandle = WId;
ScreenWindowHandle screen_window_handle(WId id);
ScreenCaptureHandle acquire_screen_capture();
void release_screen_capture(ScreenCaptureHandle capture);
bool screen_cursor_position(ScreenPoint* point);
#endif
// UI-thread registration for explicit sampling gestures. Windows cursor points
// are physical; Linux Qt points are converted to physical canvas pixels at readback.
struct CanvasColorSource {
  const void* owner{};
  ScreenWindowHandle window{};
  std::function<application::ColorSampleRequest(const std::vector<application::ColorSamplePoint>&)> sample;
  std::function<void()> poll;
  std::function<std::uint64_t()> revision;
  std::uint64_t identity{};
  // Optional gesture-scoped GPU image retention for feedback-sensitive sampling.
  std::function<bool()> begin_snapshot{};
  std::function<void()> end_snapshot{};
  std::function<core::Point(application::ColorSamplePoint)> world_at{};
  std::function<bool(const std::vector<core::EffectSelection>&)> begin_effect_snapshot{};
};
std::vector<CanvasColorSource>& canvas_color_sources();
void unregister_canvas_color_source(const void* owner);
void register_canvas_color_source(CanvasColorSource source);
struct CanvasColorSample {
  bool claimed{};
  std::optional<core::Color> color{};
  std::uint64_t source{};
  application::ColorSamplePoint point{};
  std::uint64_t revision{};
};
#ifdef _WIN32
inline CanvasColorSample sample_canvas_color(POINT screen, HWND ignored_overlay = nullptr) {
  HWND hit = WindowFromPoint(screen);
  if (ignored_overlay && (hit == ignored_overlay || IsChild(ignored_overlay,hit))) {
    // Sampling overlays intercept input but do not contribute source color.
    for (hit = GetWindow(ignored_overlay,GW_HWNDNEXT); hit; hit = GetWindow(hit,GW_HWNDNEXT)) {
      RECT bounds{};
      if (IsWindowVisible(hit) && !IsIconic(hit) && GetWindowRect(hit,&bounds) && PtInRect(&bounds,screen)) break;
    }
    for (int depth = 0; hit && depth < 32; ++depth) {
      POINT local = screen; ScreenToClient(hit,&local);
      const auto child = ChildWindowFromPointEx(hit,local,CWP_SKIPINVISIBLE|CWP_SKIPDISABLED|CWP_SKIPTRANSPARENT);
      if (!child || child == hit) break;
      hit = child;
    }
  }
  for (const auto& source : canvas_color_sources()) {
    if (!source.window || !IsWindowVisible(source.window) ||
        (hit != source.window && !IsChild(source.window, hit))) continue;
    POINT client = screen;
    if (!ScreenToClient(source.window, &client)) return {true, std::nullopt};
    return {true, std::nullopt, source.identity, {client.x,client.y}, source.revision ? source.revision() : 0};
  }
  return {};
}
inline CanvasColorSample sample_screen_color(HDC dc, POINT point, HWND ignored_overlay = nullptr) {
  const auto canvas = sample_canvas_color(point, ignored_overlay);
  if (canvas.claimed) return canvas; // Unavailable GPU data is not an inverse view guess.
  const COLORREF pixel = GetPixel(dc, point.x, point.y);
  if (pixel == CLR_INVALID) return {};
  // External desktop pixels have no reliable profile identity in GDI; explicit sRGB assumption.
  return {false, core::Color{GetRValue(pixel), GetGValue(pixel), GetBValue(pixel), 255}};
}
#else
#include "../linux/screen_color_sampling.inc"
#endif
}  // namespace vecto::ui::windows
