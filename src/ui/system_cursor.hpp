#pragma once

#include <QtGui/QCursor>
#include <optional>
#ifdef __linux__
#include <QtCore/QByteArray>
#include <QtCore/QLibrary>
#include <QtGui/QGuiApplication>
#include <QtGui/QImage>
#include <QtGui/QPixmap>
#include <QtGui/qguiapplication_platform.h>
#include <array>
#include <cstdint>
#endif

namespace vecto::ui {

#ifdef __linux__
namespace system_cursor_detail {

// Bind libXcursor's stable C ABI without requiring its development package.
struct CursorImage {
  std::uint32_t version, size, width, height, xhot, yhot, delay;
  std::uint32_t* pixels;
};
struct CursorApi {
  QLibrary library{QStringLiteral("libXcursor.so.1")};
  CursorImage* (*load)(const char*, const char*, int) =
      reinterpret_cast<decltype(load)>(library.resolve("XcursorLibraryLoadImage"));
  void (*destroy)(CursorImage*) =
      reinterpret_cast<decltype(destroy)>(library.resolve("XcursorImageDestroy"));
  char* (*theme)(Display*) =
      reinterpret_cast<decltype(theme)>(library.resolve("XcursorGetTheme"));
  int (*size)(Display*) =
      reinterpret_cast<decltype(size)>(library.resolve("XcursorGetDefaultSize"));
};

inline CursorApi& cursor_api() {
  static CursorApi api;
  return api;
}

inline Display* display() {
  auto* native = qGuiApp
      ? qGuiApp->nativeInterface<QNativeInterface::QX11Application>() : nullptr;
  return native ? native->display() : nullptr;
}

inline std::array<const char*, 3> cursor_names(Qt::CursorShape shape) {
  // Prefer standard theme names over Qt's incomplete XCB aliases, which can
  // fall back to fixed-size X11 font glyphs or built-in bitmaps.
  switch (shape) {
    case Qt::ArrowCursor: return {"left_ptr", "default"};
    case Qt::UpArrowCursor: return {"up_arrow", "center_ptr"};
    case Qt::CrossCursor: return {"crosshair", "cross"};
    case Qt::IBeamCursor: return {"text", "xterm", "ibeam"};
    case Qt::SizeVerCursor: return {"ns-resize", "size_ver", "sb_v_double_arrow"};
    case Qt::SizeHorCursor: return {"ew-resize", "size_hor", "sb_h_double_arrow"};
    case Qt::SizeBDiagCursor: return {"nesw-resize", "size_bdiag"};
    case Qt::SizeFDiagCursor: return {"nwse-resize", "size_fdiag"};
    case Qt::SizeAllCursor: return {"fleur", "all-scroll", "size_all"};
    case Qt::SplitVCursor: return {"row-resize", "split_v", "sb_v_double_arrow"};
    case Qt::SplitHCursor: return {"col-resize", "split_h", "sb_h_double_arrow"};
    case Qt::PointingHandCursor: return {"pointer", "pointing_hand", "hand2"};
    case Qt::ForbiddenCursor: return {"not-allowed", "forbidden", "crossed_circle"};
    case Qt::OpenHandCursor: return {"grab", "openhand"};
    case Qt::ClosedHandCursor: return {"grabbing", "closedhand"};
    case Qt::DragCopyCursor: return {"dnd-copy", "copy"};
    case Qt::DragMoveCursor: return {"dnd-move", "move"};
    case Qt::DragLinkCursor: return {"dnd-link", "alias", "link"};
    default: return {};  // Preserve Qt's blank, animated and custom cursors.
  }
}

}  // namespace system_cursor_detail
#endif

inline int system_cursor_size() {
#ifdef __linux__
  auto& api = system_cursor_detail::cursor_api();
  if (auto* display = system_cursor_detail::display(); display && api.size) {
    const int size = api.size(display);
    if (size > 0) return size;
  }
#endif
  return 32;
}

inline QCursor system_cursor(Qt::CursorShape shape) {
#ifdef __linux__
  const auto names = system_cursor_detail::cursor_names(shape);
  if (!names.front()) return shape;
  auto* display = system_cursor_detail::display();
  auto& api = system_cursor_detail::cursor_api();
  if (!display || !api.load || !api.destroy || !api.theme || !api.size) return shape;

  const char* theme = api.theme(display);
  const int size = api.size(display);
  const QByteArray theme_name(theme);
  // Bounded UI-thread cache shared by all widgets: pointer motion must not
  // reload files. A desktop theme/size change invalidates every cached shape.
  struct Cache {
    QByteArray theme;
    int size{-1};
    std::array<std::optional<QCursor>, Qt::LastCursor + 1> cursors;
  };
  static Cache cache;
  if (cache.size != size || cache.theme != theme_name) {
    cache.theme = theme_name;
    cache.size = size;
    cache.cursors.fill(std::nullopt);
  }
  auto& cursor = cache.cursors[static_cast<std::size_t>(shape)];
  if (cursor) return *cursor;
  cursor = QCursor(shape);

  for (const char* name : names) {
    if (!name) continue;
    auto* image = api.load(name, theme, size);
    if (!image) continue;
    const auto pixels = QImage(reinterpret_cast<const uchar*>(image->pixels),
        static_cast<int>(image->width), static_cast<int>(image->height),
        QImage::Format_ARGB32_Premultiplied).copy();
    if (!pixels.isNull()) {
      // Xcursor sizes and hotspots are already physical X11 pixels, including
      // the desktop's scale. Qt's XCB bitmap cursor consumes them unchanged.
      cursor = QCursor(QPixmap::fromImage(pixels),
          static_cast<int>(image->xhot), static_cast<int>(image->yhot));
    }
    api.destroy(image);
    break;
  }
  return *cursor;
#else
  return shape;
#endif
}

inline QCursor system_cursor(const QCursor& cursor) {
  return cursor.shape() == Qt::BitmapCursor ? cursor : system_cursor(cursor.shape());
}

// Pixel size and device pixel ratio for a custom cursor pixmap that matches
// the theme cursors: draw `pixels` square and set `device_pixel_ratio` on it.
// Its logical hotspot is the pixel position divided by the ratio.
struct SystemCursorRaster {
  int pixels{32};
  qreal device_pixel_ratio{1.0};
};
[[nodiscard]] SystemCursorRaster system_cursor_raster();

// A cursor from the desktop's cursor theme by freedesktop name (for example
// "zoom-in") for shapes Qt has no Qt::CursorShape for. It matches the size of
// the theme's other cursors on X11 and Wayland. Empty when the theme lacks the
// name or the platform has no Xcursor themes; callers supply their own fallback.
[[nodiscard]] std::optional<QCursor> themed_system_cursor(const char* name);

}  // namespace vecto::ui
