#include "ui_icons.hpp"
#include "ui_theme.hpp"

#include <QtCore/QFile>
#include <QtGui/QPixmapCache>

#include <array>
#include <cstddef>
#include <cstdint>

extern "C" {
int vecto_svg_icon(const std::uint8_t*, std::size_t, std::uint32_t, std::uint32_t, std::uint8_t**,
                   std::size_t*);
void vecto_svg_free(std::uint8_t*, std::size_t);
}

namespace vecto::ui::windows {
namespace {

// Application concepts without a same-named Lucide icon use an existing
// original asset. Authored rail/ and selection SVGs keep their own geometry.
QStringView asset_name(QStringView name) {
  struct Alias { QStringView name, asset; };
  static constexpr std::array aliases{
      Alias{u"arrow", u"arrow-big-right"}, Alias{u"capsule", u"pill"},
      Alias{u"crescent", u"moon"}, Alias{u"folder-filled", u"folder"},
      Alias{u"fractal-curve", u"waypoints"}, Alias{u"gear", u"settings"},
      Alias{u"gradient-tool", u"blend"}, Alias{u"grid", u"grid-2x2"},
      Alias{u"hypocycloid", u"sparkles"}, Alias{u"knife", u"slice"},
      Alias{u"line", u"minus"}, Alias{u"lissajous", u"waves"},
      Alias{u"mask", u"contrast"}, Alias{u"maurer-rose", u"flower"}, Alias{u"parallelogram", u"shapes"},
      Alias{u"pattern-grid", u"grid-2x2"}, Alias{u"rig-binding", u"bone"}, Alias{u"rose", u"flower"},
      Alias{u"speech-bubble", u"message-circle"}, Alias{u"spiral", u"shell"},
      Alias{u"teardrop", u"droplet"}, Alias{u"tetromino", u"blocks"},
      Alias{u"text-align-center", u"align-center"}, Alias{u"text-align-left", u"align-left"},
      Alias{u"text-align-right", u"align-right"}, Alias{u"text-justify", u"align-justify"},
      Alias{u"timeline-link", u"link"}, Alias{u"timeline-marquee", u"square-dashed"},
      Alias{u"timeline-scale", u"move-horizontal"}, Alias{u"trapezoid", u"shapes"}};
  for (const auto& alias : aliases)
    if (name == alias.name) return alias.asset;
  return name;
}

}  // namespace

QPixmap ui_icon_pixmap(QStringView name, QSize size, QByteArray color, qreal dpr) {
  if (size.isEmpty()) return {};
  dpr = std::max<qreal>(1.0, dpr);
  const auto width = static_cast<std::uint32_t>(qRound(size.width() * dpr));
  const auto height = static_cast<std::uint32_t>(qRound(size.height() * dpr));
  auto asset = asset_name(name).toString();
  if (name.startsWith(u"rail/") && !name.startsWith(u"rail/light/") && is_light_theme(ui_theme()))
    asset.insert(5, QStringLiteral("light/"));
  const bool filled = name == u"folder-filled";
  const QString key = QStringLiteral("vecto.svg/%1/%2/%3x%4/%5")
      .arg(filled ? name.toString() : asset).arg(QString::fromLatin1(name.startsWith(u"rail/") ? QByteArray{} : color))
      .arg(width).arg(height).arg(dpr);
  QPixmap cached;
  if (QPixmapCache::find(key, &cached)) return cached;
  QFile file(QStringLiteral(":/vecto/icons/%1.svg").arg(asset));
  if (!file.open(QIODevice::ReadOnly)) return {};
  QByteArray bytes = file.readAll();
  // Only resolve the SVG's theme token. Fixed colors in authored assets remain intact.
  bytes.replace("currentColor", color);
  // Lucide only ships outline folders; label-colored folders fill their body.
  if (filled) bytes.replace("fill=\"none\"", "fill=\"" + color + "\"");
  struct Buffer {
    std::uint8_t* data{};
    std::size_t size{};
    ~Buffer() { vecto_svg_free(data, size); }
  } buffer;
  if (!vecto_svg_icon(reinterpret_cast<const std::uint8_t*>(bytes.constData()),
                      static_cast<std::size_t>(bytes.size()), width, height, &buffer.data,
                      &buffer.size) ||
      buffer.size != std::size_t{width} * height * 4)
    return {};
  QImage image(buffer.data, static_cast<int>(width), static_cast<int>(height),
               static_cast<qsizetype>(width) * 4, QImage::Format_RGBA8888_Premultiplied);
  QPixmap pixmap = QPixmap::fromImage(image.copy());
  pixmap.setDevicePixelRatio(dpr);
  QPixmapCache::insert(key, pixmap);
  return pixmap;
}

}  // namespace vecto::ui::windows
