#pragma once

#include "vecto/application/asset_palette.hpp"
#include <QtCore/QCache>
#include <QtCore/QObject>
#include <QtCore/QSet>
#include <QtCore/QThreadPool>
#include <QtGui/QPixmap>
#include <QtGui/QImage>

#include <functional>
#include <optional>
#include <stop_token>

class QFileInfo;

namespace vecto::ui::windows {

struct FilePreview final {
  enum class State { ready, unavailable, unsupported, failed };
  QImage image;
  QSizeF dimensions;
  application::AssetPalette palette;
  QString error;
  std::optional<std::int64_t> native_preview_frame;
  State state{State::ready};
};

// Asynchronous, byte-bounded preview cache for file and asset browsers. Raster
// formats decode through Qt image readers (or image_io for EXR/TGA/DDS/TIFF),
// SVG rasterizes through the SVG codec bridge; all work runs off the UI thread.
class FileThumbnails final : public QObject {
 public:
  enum class Background { transparent, automatic_checkerboard, light, dark, checkerboard };
  explicit FileThumbnails(QObject* parent, int workers = 0, Background background = Background::transparent);
  ~FileThumbnails() override;

  std::function<void()> updated;  // A requested preview finished loading.

  static bool supported(const QFileInfo& info);
  // Cached preview fitting `side` device pixels, or null while loading/unsupported.
  QPixmap thumbnail(const QFileInfo& info, int side, const QString& resource_directory = {});
  using Loader = std::function<QImage(int, std::stop_token)>;
  QPixmap thumbnail(const QString& source_key, int side, Loader);
  // Worker-only file adapter shared by browser analysis and the References preview.
  static FilePreview load_preview(const QFileInfo&, int side, const QString& resources,
      bool provider_icon, std::stop_token = {});
  static QImage with_background(const QImage&, Background);
  void set_background(Background value) { background_ = value; }
  // Uses the same bounded pool/queue as visible thumbnails. False means retry later.
  bool inspect(const QFileInfo&, const QString& resources, bool provider_icon,
      std::function<void(FilePreview)>);
  // Drops queued (not yet running) work, e.g. after leaving a folder.
  void cancel_pending();

 private:
  void finished(const QString& key, const QImage& image);

  QThreadPool pool_;
  QCache<QString, QPixmap> cache_;
  QSet<QString> pending_;
  QSet<QString> failed_;
  std::stop_source stop_;
  Background background_;
};

}  // namespace vecto::ui::windows

Q_DECLARE_METATYPE(vecto::ui::windows::FilePreview)
