#include "system_cursor.hpp"

#ifdef __linux__
#include <QtCore/QSettings>
#include <QtCore/QStandardPaths>
#include <QtCore/QPointF>
#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#endif

namespace vecto::ui {

#ifdef __linux__
namespace {

struct ThemeRequest {
  QByteArray theme;
  int load_size{};      // Xcursor nominal size to load, in buffer pixels.
  qreal buffer_scale{}; // Pixmap device pixel ratio for the loaded image.
};

// Without an X11 display (native Wayland), Qt reads only XCURSOR_THEME and
// XCURSOR_SIZE. Plasma keeps the user's choice in kcminputrc and draws its
// own default (Breeze) when nothing is set there.
ThemeRequest wayland_request() {
  const QSettings input(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) +
                            QStringLiteral("/kcminputrc"),
                        QSettings::IniFormat);
  QByteArray theme = qgetenv("XCURSOR_THEME");
  if (theme.isEmpty()) theme = input.value(QStringLiteral("Mouse/cursorTheme")).toString().toUtf8();
  if (theme.isEmpty() && qEnvironmentVariable("XDG_CURRENT_DESKTOP").contains(QStringLiteral("KDE")))
    theme = QByteArrayLiteral("breeze_cursors");
  if (theme.isEmpty()) theme = QByteArrayLiteral("default");

  int logical = qEnvironmentVariableIntValue("XCURSOR_SIZE");
  if (logical <= 0) logical = input.value(QStringLiteral("Mouse/cursorSize")).toInt();
  if (logical <= 0) logical = 24;

  // Wayland buffer scales are whole numbers; Qt uses the pixmap ratio as the
  // buffer scale, so a fractional ratio would make the cursor too large.
  const qreal ratio = qGuiApp ? qGuiApp->devicePixelRatio() : 1.0;
  const int scale = std::max(1, int(std::ceil(ratio)));
  return {theme, logical * scale, qreal(scale)};
}

ThemeRequest current_request() {
  auto& api = system_cursor_detail::cursor_api();
  if (auto* display = system_cursor_detail::display(); display && api.theme && api.size) {
    // Xcursor sizes and hotspots on X11 are already physical pixels.
    return {QByteArray(api.theme(display)), api.size(display), 1.0};
  }
  return wayland_request();
}

} // namespace

SystemCursorRaster system_cursor_raster() {
  const auto request = current_request();
  return {request.load_size > 0 ? request.load_size : 32, request.buffer_scale};
}

std::optional<QCursor> themed_system_cursor(const char* name) {
  auto& api = system_cursor_detail::cursor_api();
  if (!name || !api.load || !api.destroy) return std::nullopt;
  const auto request = current_request();

  // UI-thread cache: pointer changes must not reload theme files.
  struct Entry {
    QByteArray theme;
    int load_size{-1};
    std::optional<QCursor> cursor;
  };
  static std::map<std::string, Entry> cache;
  auto& entry = cache[name];
  if (entry.load_size == request.load_size && entry.theme == request.theme) return entry.cursor;
  entry = {request.theme, request.load_size, std::nullopt};

  auto* image = api.load(name, request.theme.constData(), request.load_size);
  if (!image) return std::nullopt;
  QImage pixels = QImage(reinterpret_cast<const uchar*>(image->pixels),
                         static_cast<int>(image->width), static_cast<int>(image->height),
                         QImage::Format_ARGB32_Premultiplied).copy();
  // Themes may lack the exact size; scale the nearest one to the request.
  const qreal fit = image->size > 0 ? qreal(request.load_size) / qreal(image->size) : 1.0;
  QPointF hotspot(image->xhot, image->yhot);
  api.destroy(image);
  if (pixels.isNull()) return std::nullopt;
  if (std::abs(fit - 1.0) > 1e-6) {
    pixels = pixels.scaled(qRound(pixels.width() * fit), qRound(pixels.height() * fit),
                           Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    hotspot *= fit;
  }
  auto pixmap = QPixmap::fromImage(pixels);
  pixmap.setDevicePixelRatio(request.buffer_scale);
  // QCursor hotspots are in device-independent pixels of the pixmap.
  hotspot /= request.buffer_scale;
  entry.cursor = QCursor(pixmap, qRound(hotspot.x()), qRound(hotspot.y()));
  return entry.cursor;
}
#else
SystemCursorRaster system_cursor_raster() {
  return {32, 1.0};
}

std::optional<QCursor> themed_system_cursor(const char*) { return std::nullopt; }
#endif

} // namespace vecto::ui
