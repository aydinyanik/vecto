#include "file_thumbnails.hpp"
#include "vecto/application/native_asset.hpp"
#include "../../document/project_thumbnail.hpp"
#include <QtCore/QDir>

#include <QtCore/QDateTime>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QThread>
#include <QtCore/QXmlStreamReader>
#include <QtCore/QRegularExpression>
#include <QtGui/QColorSpace>
#include <QtGui/QImage>
#include <QtGui/QImageReader>
#include <QtGui/QPainter>

#ifdef VECTO_LINKED_IMAGES
#include "vecto/application/svg_import.hpp"
#include "vecto/color/processor.hpp"
#include "vecto/image_io/image_io.hpp"
#endif

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace vecto::ui::windows {
namespace {

constexpr int kCacheKilobytes = 96 * 1024;
constexpr qint64 kSvgByteLimit = 32LL * 1024 * 1024;
constexpr qint64 kCodecByteLimit = 128LL * 1024 * 1024;
// Above this a PNG takes the sampled decoder: Qt would hold the whole image (4 bytes per pixel).
constexpr qint64 kLargePngPixels = 2048LL * 2048;
constexpr qsizetype kFailedLimit = 4096;

bool svg_suffix(const QString& suffix) {
  return suffix == QStringLiteral("svg") || suffix == QStringLiteral("svgz");
}

// Formats Qt's bundled readers lack but the image pipeline decodes.
bool codec_suffix(const QString& suffix) {
  static const QSet<QString> formats{QStringLiteral("exr"), QStringLiteral("tga"), QStringLiteral("dds"),
      QStringLiteral("tif"), QStringLiteral("tiff"), QStringLiteral("hdr"), QStringLiteral("webp"),
      QStringLiteral("psd")};
  return formats.contains(suffix);
}

const QSet<QString>& qt_suffixes() {
  static const QSet<QString> formats = [] {
    QSet<QString> result;
    for (const auto& format : QImageReader::supportedImageFormats())
      result.insert(QString::fromLatin1(format).toLower());
    // Formats Qt reads but which are not useful previews.
    result.remove(QStringLiteral("svg"));
    result.remove(QStringLiteral("svgz"));
    return result;
  }();
  return formats;
}

// Requests are served from a few fixed pixel sizes so zooming reuses decodes.
int bucket_for(int side) {
  for (const int bucket : {64, 128, 256, 512})
    if (side <= bucket) return bucket;
  return 512;
}

QImage read_qt(const QString& path, int bucket) {
  QImageReader reader(path);
  reader.setAutoTransform(true);
  const QSize size = reader.size();
  if (size.isValid() && (size.width() > bucket || size.height() > bucket))
    reader.setScaledSize(size.scaled(bucket, bucket, Qt::KeepAspectRatio).expandedTo({1, 1}));
  QImage image = reader.read();
  if (image.colorSpace().isValid()) image = image.convertedToColorSpace(QColorSpace::SRgb);
  if (!image.isNull() && (image.width() > bucket || image.height() > bucket))
    image = image.scaled(bucket, bucket, Qt::KeepAspectRatio, Qt::SmoothTransformation);
  return image;
}

#ifdef VECTO_LINKED_IMAGES
QByteArray read_bytes(const QString& path, qint64 limit) {
  QFile file(path);
  if (file.size() > limit || !file.open(QIODevice::ReadOnly)) return {};
  return file.readAll();
}

std::span<const std::uint8_t> span_of(const QByteArray& bytes) {
  return {reinterpret_cast<const std::uint8_t*>(bytes.constData()), static_cast<std::size_t>(bytes.size())};
}

QImage read_svg(const QString& path, int bucket, const QString& resource_directory) {
  const QByteArray bytes = read_bytes(path, kSvgByteLimit);
  if (bytes.isEmpty()) return {};
  const QByteArray folder = (resource_directory.isEmpty() ? QFileInfo(path).absolutePath() : resource_directory).toUtf8();
  const auto thumbnail = application::render_svg_thumbnail(
      span_of(bytes), {folder.constData(), static_cast<std::size_t>(folder.size())},
      static_cast<std::uint32_t>(bucket));
  return QImage(thumbnail.rgba.data(), static_cast<int>(thumbnail.width), static_cast<int>(thumbnail.height),
                static_cast<qsizetype>(thumbnail.width) * 4, QImage::Format_RGBA8888_Premultiplied).copy();
}

// Thumbnail pixels average up to kSamples x kSamples evenly spaced source pixels of their
// area instead of every pixel: a 4K source then decodes ~4 of every 15 rows and converts
// ~1 in 14 pixels of those, and the thumbnail stays a faithful reduction.
constexpr int kSamples = 4;

class ThumbnailSampler {
 public:
  ThumbnailSampler(int width, int height, int bucket)
      : target_(QSize(width, height).scaled(std::min(width, bucket), std::min(height, bucket),
                                            Qt::KeepAspectRatio).expandedTo({1, 1})),
        sums_(static_cast<std::size_t>(target_.width()) * target_.height()),
        counts_(sums_.size()) {
    place(height, target_.height(), rows_, row_cells_);
    place(width, target_.width(), columns_, column_cells_);
  }

  [[nodiscard]] image_io::RowSelection selection() const { return {rows_, columns_}; }

  // One selected row, holding the selected columns in order.
  void add_row(std::uint32_t y, std::span<const color::Pixel> row) {
    while (next_ < rows_.size() && rows_[next_] < y) ++next_;
    if (next_ == rows_.size() || rows_[next_] != y || row.size() != columns_.size()) return;
    const auto base = static_cast<std::size_t>(row_cells_[next_]) * target_.width();
    for (std::size_t i = 0; i < row.size(); ++i) {
      auto& sum = sums_[base + column_cells_[i]];
      for (int c = 0; c < 4; ++c) sum[c] += row[i][c];
      ++counts_[base + column_cells_[i]];
    }
    ++added_;
  }

  // A whole decoded image (rotated sources are not streamed).
  void add_image(std::span<const color::Pixel> pixels, int width) {
    std::vector<color::Pixel> picked(columns_.size());
    for (const auto y : rows_) {
      for (std::size_t i = 0; i < columns_.size(); ++i)
        picked[i] = pixels[static_cast<std::size_t>(y) * width + columns_[i]];
      add_row(y, picked);
    }
  }

  [[nodiscard]] bool complete() const noexcept { return added_ == rows_.size(); }
  [[nodiscard]] QSize target() const noexcept { return target_; }

  std::vector<color::Pixel> finish() {
    for (std::size_t i = 0; i < sums_.size(); ++i)
      for (auto& channel : sums_[i]) channel /= static_cast<float>(std::max(1, counts_[i]));
    return std::move(sums_);
  }

 private:
  // Evenly spaced samples inside each cell's source span [first, end).
  static void place(int source, int target, std::vector<std::uint32_t>& samples, std::vector<int>& cells) {
    for (int cell = 0; cell < target; ++cell) {
      const int first = cell * source / target;
      const int end = std::max(first + 1, (cell + 1) * source / target);
      const int count = std::min(end - first, kSamples);
      for (int j = 0; j < count; ++j) {
        const auto at = static_cast<std::uint32_t>(first + (2 * j + 1) * (end - first) / (2 * count));
        if (!samples.empty() && at <= samples.back()) continue;  // keep the selection strictly increasing
        samples.push_back(at);
        cells.push_back(cell);
      }
    }
  }

  QSize target_;
  std::vector<std::uint32_t> rows_, columns_;
  std::vector<int> row_cells_, column_cells_;
  std::vector<color::Pixel> sums_;
  std::vector<int> counts_;
  std::size_t next_{}, added_{};
};

// Decodes only the sampled rows and pixels, then converts to sRGB. A rotated image is decoded
// whole (decode_rows falls back) and sampled from its pixels.
// A stop request ends the decode (decode throws) and the sampling between rows.
QImage read_codec(const QString& path, int bucket, std::stop_token stop) {
  // Read from the file where it lies; the size limit is the one a whole-file read used.
  const QFileInfo info(path);
  if (!info.isFile() || info.size() <= 0 || info.size() > kCodecByteLimit || stop.stop_requested()) return {};
  // OpenEXR and Radiance HDR are scene-linear by convention; a thumbnail shows them as linear
  // sRGB instead of waiting for an assigned input space. Other files keep their own tags.
  const QString suffix = info.suffix().toLower();
  const auto input = suffix == QStringLiteral("exr") || suffix == QStringLiteral("hdr")
      ? image_io::InputSpace::assign_linear_srgb : image_io::InputSpace::automatic;
  std::optional<ThumbnailSampler> sampler;
  const auto decoded = image_io::decode_rows(std::filesystem::path(path.toStdWString()),
      [&](const image_io::Metadata&, std::uint32_t y, std::span<const color::Pixel> row) {
        if (sampler && !stop.stop_requested()) sampler->add_row(y, row);
      },
      input, {}, stop, info.fileName().toStdString(),
      [&](const image_io::Metadata& metadata) {
        sampler.emplace(static_cast<int>(metadata.width), static_cast<int>(metadata.height), bucket);
        return sampler->selection();
      });
  const int width = static_cast<int>(decoded.metadata.width);
  const int height = static_cast<int>(decoded.metadata.height);
  if (width <= 0 || height <= 0 || stop.stop_requested()) return {};
  if (!decoded.pixels.empty()) {
    if (decoded.pixels.size() != static_cast<std::size_t>(width) * height) return {};
    sampler.emplace(width, height, bucket);
    sampler->add_image(decoded.pixels, width);
  }
  if (!sampler || !sampler->complete()) return {};
  const QSize target = sampler->target();
  auto pixels = sampler->finish();
  color::Processor(color::Direction::working_to_srgb).apply(pixels, true);
  QImage image(target, QImage::Format_RGBA8888_Premultiplied);
  for (int y = 0; y < target.height(); ++y) {
    auto* row = image.scanLine(y);
    for (int x = 0; x < target.width(); ++x) {
      const auto& pixel = pixels[static_cast<std::size_t>(y) * target.width() + x];
      const float alpha = std::clamp(pixel[3], 0.0F, 1.0F);
      for (int c = 0; c < 4; ++c) {
        const float value = c == 3 ? alpha : std::clamp(pixel[c], 0.0F, alpha);
        row[x * 4 + c] = static_cast<uchar>(std::lround(value * 255.0F));
      }
    }
  }
  return image;
}
#endif

QImage load(const QString& path, const QString& suffix, int bucket, [[maybe_unused]] const QString& resource_directory,
           [[maybe_unused]] std::stop_token stop) {
  try {
#ifdef VECTO_LINKED_IMAGES
    if (svg_suffix(suffix)) return read_svg(path, bucket, resource_directory);
    if (codec_suffix(suffix) && !qt_suffixes().contains(suffix)) return read_codec(path, bucket, stop);
    // Qt decodes a PNG at full size before scaling it; a large one is sampled instead.
    if (suffix == QStringLiteral("png")) {
      const QSize size = QImageReader(path).size();
      if (size.isValid() && qint64(size.width()) * size.height() > kLargePngPixels)
        return read_codec(path, bucket, stop);
    }
#endif
    if (suffix == QStringLiteral("vecto")) {
      const auto directory = QFileInfo(path).absolutePath();
      if (QFileInfo::exists(directory + "/selection.info")) return read_qt(directory + "/preview.png", bucket);
      // A saved document shows the Thumbnail.png its last save rendered.
      const auto png = core::project_storage::read_thumbnail(std::filesystem::path(path.toStdU16String()));
      if (!png) return {};
      QImage image = QImage::fromData(reinterpret_cast<const uchar*>(png->data()), static_cast<int>(png->size()), "PNG");
      if (!image.isNull() && (image.width() > bucket || image.height() > bucket))
        image = image.scaled(bucket, bucket, Qt::KeepAspectRatio, Qt::SmoothTransformation);
      return image;
    }
    return read_qt(path, bucket);
  } catch (...) {
    return {};  // Unreadable files keep their type icon.
  }
}

QImage apply_background(const QImage& image, FileThumbnails::Background background) {
  if (image.isNull()) return image;
  if (background == FileThumbnails::Background::transparent) return image;
  // Straight RGB keeps translucent white strokes from looking like dark pixels.
  const QImage pixels = image.convertToFormat(QImage::Format_ARGB32);
  double coverage{}, dark{}, light{};
  for (int y = 0; y < pixels.height(); ++y) {
    const auto* row = reinterpret_cast<const QRgb*>(pixels.constScanLine(y));
    for (int x = 0; x < pixels.width(); ++x) {
      const QRgb pixel = row[x];
      const int alpha = qAlpha(pixel);
      if (alpha == 0) continue;
      coverage += alpha;
      const int red = qRed(pixel), green = qGreen(pixel), blue = qBlue(pixel);
      // Saturated/color artwork keeps the browser's existing neutral background.
      if (std::max({red, green, blue}) - std::min({red, green, blue}) > 32) continue;
      const double brightness = .2126 * red + .7152 * green + .0722 * blue;
      if (brightness <= 96) dark += alpha;
      if (brightness >= 160) light += alpha;
    }
  }
  // Alpha-weighted predominance ignores transparent padding and faint edge noise.
  if (background == FileThumbnails::Background::automatic_checkerboard &&
      (coverage == 0 || std::max(dark, light) < .8 * coverage)) return image;
  const bool dark_background = background == FileThumbnails::Background::dark ||
      (background == FileThumbnails::Background::automatic_checkerboard && light > dark);
  QImage result = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
  result.setDevicePixelRatio(1);
  {
    QPainter painter(&result);
    // Match the existing light/dark transparency-preview palette.
    painter.fillRect(result.rect(), dark_background ? QColor(51, 51, 51) : QColor(Qt::white));
    const QColor alternate = dark_background ? QColor(71, 71, 71) : QColor(217, 217, 217);
    const int cell = std::max(4, std::min(result.width(), result.height()) / 12);
    for (int y = 0; y < result.height(); y += cell)
      for (int x = 0; x < result.width(); x += cell)
        if (background != FileThumbnails::Background::light && background != FileThumbnails::Background::dark &&
            (x / cell + y / cell) % 2) painter.fillRect(x, y, cell, cell, alternate);
    painter.drawImage(result.rect(), image);
  }
  result.setDevicePixelRatio(image.devicePixelRatio());
  return result;
}

}  // namespace

QImage FileThumbnails::with_background(const QImage& image, Background background) {
  return apply_background(image, background);
}

FilePreview FileThumbnails::load_preview(const QFileInfo& file, int side, const QString& resources,
    bool provider_icon, std::stop_token stop) {
  FilePreview result;
  if (!file.isFile()) {
    result.state = FilePreview::State::unavailable;
    result.error = "Source unavailable. Reconnect its library or restore the file.";
    return result;
  }
  if (file.suffix().compare("vecto", Qt::CaseInsensitive) == 0) {
    if (!QFileInfo::exists(file.dir().filePath("selection.info"))) {
      result.state = FilePreview::State::unsupported;
      result.error = "This whole-document template has no selection preview. Use Open Copy to inspect its authored content.";
      return result;
    }
    try {
      const auto info = application::read_native_asset_info(std::filesystem::path(file.absolutePath().toStdU16String()));
      result.dimensions = {info.preview_bounds.width, info.preview_bounds.height};
      result.native_preview_frame = info.preview_frame;
    } catch (const std::exception& error) {
      result.state = FilePreview::State::failed; result.error = QString::fromUtf8(error.what()); return result;
    }
  }
  if (stop.stop_requested()) return result;
  result.image = load(file.absoluteFilePath(), file.suffix().toLower(), std::clamp(side, 1, 2048), resources, stop);
  if (result.image.isNull()) {
    result.state = FilePreview::State::failed;
    result.error = "Preview failed: the source is unreadable or its format/resources are unsupported.";
    return result;
  }
  bool current_color{}, fixed_color{}, safe_paints = true;
  QSet<QRgb> neutral_paints;
  if (file.suffix().compare("svg", Qt::CaseInsensitive) == 0) {
    QFile svg(file.absoluteFilePath());
    if (svg.size() <= kSvgByteLimit && svg.open(QIODevice::ReadOnly)) {
      QXmlStreamReader xml(svg.readAll());
      while (!xml.atEnd() && !stop.stop_requested()) {
        xml.readNext();
        if (!xml.isStartElement()) continue;
        if (xml.name() == u"svg" && result.dimensions.isEmpty()) {
          const auto box = xml.attributes().value("viewBox").toString().split(QRegularExpression("[\\s,]+"), Qt::SkipEmptyParts);
          if (box.size() == 4) result.dimensions = {box[2].toDouble(), box[3].toDouble()};
          else result.dimensions = {xml.attributes().value("width").toDouble(), xml.attributes().value("height").toDouble()};
        }
        if (xml.name() == u"image" || xml.name() == u"filter" || xml.name() == u"linearGradient" ||
            xml.name() == u"radialGradient" || xml.name() == u"style" || xml.name() == u"pattern") safe_paints = false;
        for (const auto& attribute : xml.attributes()) {
          if (attribute.name() == u"style" || attribute.name() == u"color") safe_paints = false;
          if (attribute.name() != u"fill" && attribute.name() != u"stroke") continue;
          const auto value = attribute.value().toString().trimmed().toLower();
          if (value == "none" || value == "inherit") continue;
          if (value == "currentcolor") { current_color = true; continue; }
          fixed_color = true;
          const QColor color(value);
          if (!color.isValid() || color.red() != color.green() || color.green() != color.blue()) safe_paints = false;
          else neutral_paints.insert(color.rgb());
        }
      }
      if (xml.hasError()) safe_paints = false;
    }
  } else if (!result.native_preview_frame) {
    QImageReader reader(file.absoluteFilePath());
    result.dimensions = reader.size();
  }
  if (stop.stop_requested()) return {};
  const auto small = result.image.scaled(128, 128, Qt::KeepAspectRatio, Qt::SmoothTransformation)
      .convertToFormat(QImage::Format_RGBA8888);
  result.palette = application::extract_asset_palette({small.constBits(), static_cast<std::size_t>(small.sizeInBytes())});
  // Provider icon provenance or an explicit currentColor contract is required.
  // A gray photograph or ordinary fixed-color SVG is never classified by pixels.
  result.palette.recolorable = !result.palette.colors.empty() && safe_paints &&
      file.suffix().compare("svg", Qt::CaseInsensitive) == 0 &&
      ((current_color && !fixed_color) || (provider_icon && neutral_paints.size() <= 1));
  return result;
}

bool FileThumbnails::inspect(const QFileInfo& file, const QString& resources, bool provider_icon,
    std::function<void(FilePreview)> ready) {
  if (pending_.size() >= 16) return false;  // Leave room for newly visible thumbnails.
  const auto key = "inspect|" + file.absoluteFilePath();
  if (pending_.contains(key)) return false;
  pending_.insert(key);
  const auto stop = stop_.get_token();
  pool_.start([this, key, file, resources, provider_icon, ready = std::move(ready), stop] {
    FilePreview result;
    try { result = load_preview(file, 128, resources, provider_icon, stop); }
    catch (const std::exception& error) { result.state = FilePreview::State::failed; result.error = QString::fromUtf8(error.what()); }
    result.image = {};  // Palette/dimensions only; retain no per-asset pixel surfaces.
    QMetaObject::invokeMethod(this, [this, key, ready, result = std::move(result), stop] {
      if (stop.stop_requested()) return;
      pending_.remove(key); ready(result);
    }, Qt::QueuedConnection);
  });
  return true;
}

FileThumbnails::FileThumbnails(QObject* parent, int workers, Background background)
    : QObject(parent), background_(background) {
  pool_.setMaxThreadCount(workers > 0 ? workers : std::max(1, QThread::idealThreadCount() / 2));
  cache_.setMaxCost(kCacheKilobytes);
  qt_suffixes();  // Plugin discovery stays on the UI thread.
}

FileThumbnails::~FileThumbnails() {
  stop_.request_stop();
  pool_.clear();
  pool_.waitForDone();
}

bool FileThumbnails::supported(const QFileInfo& info) {
  if (!info.isFile()) return false;
  const QString suffix = info.suffix().toLower();
  if (suffix == QStringLiteral("vecto")) return true;  // Library assets and saved thumbnails.
#ifdef VECTO_LINKED_IMAGES
  if (svg_suffix(suffix) || codec_suffix(suffix)) return true;
#endif
  return qt_suffixes().contains(suffix);
}

QPixmap FileThumbnails::thumbnail(const QFileInfo& info, int side, const QString& resource_directory) {
  if (!supported(info)) return {};
  const QString path = info.absoluteFilePath();
  const QString key = QStringLiteral("%1|%2|%3|%4").arg(path).arg(info.lastModified().toMSecsSinceEpoch()).arg(info.size()).arg(resource_directory);
  const QString suffix = info.suffix().toLower();
  return thumbnail(key, side, [path, suffix, resource_directory](int bucket, std::stop_token stop) {
    return load(path, suffix, bucket, resource_directory, stop);
  });
}

QPixmap FileThumbnails::thumbnail(const QString& source_key, int side, Loader loader) {
  const int bucket = bucket_for(side);
  const auto background = background_;
  const QString key = source_key + '|' + QString::number(bucket) + '|' + QString::number(static_cast<int>(background));
  if (const QPixmap* cached = cache_.object(key)) return *cached;
  if (pending_.contains(key) || failed_.contains(key) || pending_.size() >= 64) return {};
  pending_.insert(key);
  const auto stop = stop_.get_token();
  // The destructor waits for running jobs, so `this` outlives every job.
  pool_.start([this, key, loader = std::move(loader), bucket, stop, background] {
    QImage image;
    try {
      if (!stop.stop_requested()) image = loader(bucket, stop);
      if (!stop.stop_requested()) image = with_background(image, background);
    } catch (...) { }
    QMetaObject::invokeMethod(this, [this, key, image, stop] {
      if (!stop.stop_requested()) finished(key, image);
    }, Qt::QueuedConnection);
  });
  return {};
}

void FileThumbnails::finished(const QString& key, const QImage& image) {
  pending_.remove(key);
  if (image.isNull()) {
    if (failed_.size() >= kFailedLimit) failed_.clear();
    failed_.insert(key);
    if (updated) updated();
    return;
  }
  auto* pixmap = new QPixmap(QPixmap::fromImage(image));
  cache_.insert(key, pixmap, std::max<qsizetype>(1, image.sizeInBytes() / 1024));
  if (updated) updated();
}

void FileThumbnails::cancel_pending() {
  stop_.request_stop(); stop_ = std::stop_source{};
  pool_.clear();
  pending_.clear();
  failed_.clear();
}

}  // namespace vecto::ui::windows
