#include "clipboard_image.hpp"

#include "vecto/core/image_intent.hpp"
#include "vecto/core/image_limits.hpp"
#include <QtCore/QBuffer>
#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QMimeData>
#include <QtCore/QSaveFile>
#include <QtCore/QStandardPaths>
#include <QtGui/QColorSpace>
#include <QtGui/QImage>
#include <cstdint>
#include <future>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>

namespace vecto::ui::windows {

namespace {

// zlib level 1: Qt maps PNG quality to a level as (100 - quality) * 9 / 91. On a 6000x4000 photo
// this takes 1.1 s for 21 MB, against 3.9 s for 18 MB at Qt's default level.
constexpr int kClipboardPngQuality = 80;

QByteArray encode_png(const QImage& image) {
  QByteArray bytes;
  QBuffer buffer(&bytes);
  if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "PNG", kClipboardPngQuality))
    throw std::runtime_error("Could not encode the clipboard image as PNG");
  return bytes;
}

core::ImageIntent linked_source(const QByteArray& bytes) {
  if (static_cast<std::uint64_t>(bytes.size()) > core::image_limits::source_bytes)
    throw std::runtime_error("Clipboard image exceeds the source size limit");
  const auto root = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
  const auto directory = root + QStringLiteral("/clipboard-images");
  if (root.isEmpty() || !QDir().mkpath(directory))
    throw std::runtime_error("Could not create the clipboard image folder");
  const auto digest = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex();
  const auto path = directory + '/' + QString::fromLatin1(digest) + QStringLiteral(".png");
  if (!QFileInfo::exists(path)) {
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
      throw std::runtime_error("Could not save the clipboard image: " + file.errorString().toStdString());
  }
  auto original = std::make_shared<core::ImageOriginal>();
  original->bytes.assign(bytes.begin(), bytes.end());
  core::ImageIntent intent;
  intent.name = "Clipboard Image";
  intent.locator = path.toUtf8().toStdString();
  intent.digest = digest.toStdString();
  intent.original = std::move(original);
  return intent;
}

// Untagged 8-bit RGB(A): its encoded PNG decodes exactly as these rows convert. Other images
// (color-tagged, deeper, gray, indexed) keep their full meaning through the PNG decoder.
bool plain_srgb8(const QImage& image) {
  if (image.colorSpace().isValid()) return false;
  switch (image.format()) {
    case QImage::Format_RGB32:
    case QImage::Format_ARGB32:
    case QImage::Format_ARGB32_Premultiplied:
    case QImage::Format_RGB888:
    case QImage::Format_BGR888:
    case QImage::Format_RGBX8888:
    case QImage::Format_RGBA8888:
    case QImage::Format_RGBA8888_Premultiplied:
      return true;
    default:
      return false;
  }
}

std::shared_ptr<const core::ImagePixels> converted_pixels(const QImage& image, std::stop_token stop) {
  const bool alpha = image.hasAlphaChannel();
  const auto rgba = image.convertToFormat(alpha ? QImage::Format_RGBA8888 : QImage::Format_RGBX8888);
  const std::span bytes(rgba.constBits(), static_cast<std::size_t>(rgba.sizeInBytes()));
  return ImageLinkJob::convert_srgb8(bytes, static_cast<std::uint32_t>(rgba.width()),
                                     static_cast<std::uint32_t>(rgba.height()),
                                     static_cast<std::size_t>(rgba.bytesPerLine()), alpha, std::move(stop));
}

GeneratedImageSource source_from_image(const QImage& image, std::stop_token stop) {
  if (!plain_srgb8(image)) return {linked_source(encode_png(image)), nullptr};
  // The same straight pixels feed both the file and the conversion, so the placed image
  // matches what the saved document reloads. Its pixels need no second decode of that file.
  const auto straight = image.convertToFormat(image.hasAlphaChannel() ? QImage::Format_ARGB32 : QImage::Format_RGB32);
  auto pixels = std::async(std::launch::async, [&] { return converted_pixels(straight, stop); });
  auto intent = linked_source(encode_png(straight));
  return {std::move(intent), pixels.get()};
}

}  // namespace

ImageLinkJob::SourceStep clipboard_image_source(const QMimeData& mime, QString& error) {
  QByteArray bytes = mime.data(QStringLiteral("image/png"));
  if (!bytes.isEmpty())
    return [bytes = std::move(bytes)](std::stop_token) { return GeneratedImageSource{linked_source(bytes), nullptr}; };
  const auto image = qvariant_cast<QImage>(mime.imageData());
  if (image.isNull()) {
    error = QStringLiteral("The clipboard does not contain a readable image");
    return {};
  }
  if (image.width() > static_cast<int>(core::image_limits::dimension) ||
      image.height() > static_cast<int>(core::image_limits::dimension) ||
      static_cast<std::uint64_t>(image.width()) * static_cast<std::uint64_t>(image.height()) * 16 >
          core::image_limits::decoded_budget()) {
    error = QStringLiteral("Clipboard image exceeds the image size limit");
    return {};
  }
  return [image](std::stop_token stop) { return source_from_image(image, std::move(stop)); };
}

}  // namespace vecto::ui::windows
