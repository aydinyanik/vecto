#include "brush_thumbnail_store.hpp"
#include "brush_preview.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/document_codec.hpp"
#include <QtCore/QCoreApplication>
#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QSaveFile>
#include <QtCore/QSet>
#include <QtCore/QStandardPaths>
#include <QtCore/QThread>
#include <QtGui/QImageWriter>
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace vecto::ui::windows {
namespace {

// Bump when thumbnail composition changes in a way old stored images must not show.
constexpr auto kStoreVersion = "v1";
constexpr auto kStampText = "VectoBrushThumbnail";
constexpr std::size_t kImageBudget = 96u << 20;

// Built-in presets ship as one pack: "VBT1", then per image a big-endian name
// length, UTF-8 name, big-endian byte count and PNG bytes.
class ShippedThumbnails {
 public:
  static const ShippedThumbnails& get() {
    static const ShippedThumbnails pack;
    return pack;
  }
  QByteArray find(const QString& name) const { return entries_.value(name); }

 private:
  ShippedThumbnails() {
    QFile file(QStringLiteral(":/brush-thumbnails/brush-thumbnails.pack"));
    if (!file.open(QIODevice::ReadOnly)) return;
    data_ = file.readAll();
    const auto read = [this](qsizetype& at) -> std::optional<quint32> {
      if (at + 4 > data_.size()) return std::nullopt;
      const auto* bytes = reinterpret_cast<const uchar*>(data_.constData() + at);
      at += 4;
      return quint32(bytes[0]) << 24 | quint32(bytes[1]) << 16 | quint32(bytes[2]) << 8 | bytes[3];
    };
    if (!data_.startsWith("VBT1")) return;
    for (qsizetype at = 4; at < data_.size();) {
      const auto name_size = read(at);
      if (!name_size || at + qsizetype(*name_size) > data_.size()) return;
      const auto name = QString::fromUtf8(data_.constData() + at, *name_size);
      at += *name_size;
      const auto size = read(at);
      if (!size || at + qsizetype(*size) > data_.size()) return;
      entries_.insert(name, QByteArray::fromRawData(data_.constData() + at, *size));
      at += *size;
    }
  }
  QByteArray data_;
  QHash<QString, QByteArray> entries_;
};

QImage decode(const QByteArray& bytes) {
  QImage image;
  if (!bytes.isEmpty()) image.loadFromData(bytes, "PNG");
  return image;
}

// Pixel ratios the shipped pack carries, best stand-ins first.
constexpr std::array kStandIns{2.0, 1.0};

}  // namespace

QSize brush_thumbnail_logical_size(BrushThumbnailSize size) {
  return size == BrushThumbnailSize::panel ? QSize(224, 96) : QSize(100, 34);
}

QString brush_thumbnail_key(const core::AppearanceEntry& stroke) {
  // Reuse the authoritative codec on a one-object document, then number ids in
  // order of appearance: presets regenerate their ids on every load.
  core::Document document;
  const auto owner = document.create_rectangle();
  auto entry = stroke;
  if (entry.id.text().empty()) entry.id = core::make_uuid_v7();
  if (!document.appearance.apply_appearance_entry(owner, entry)) return {};
  auto text = QString::fromStdString(core::DocumentCodec::encode(document));
  static const QRegularExpression uuid(QStringLiteral(
      "[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}"));
  QHash<QString, QString> ordinals;
  QString normalized;
  normalized.reserve(text.size());
  qsizetype last = 0;
  for (auto matches = uuid.globalMatch(text); matches.hasNext();) {
    const auto match = matches.next();
    normalized += QStringView(text).mid(last, match.capturedStart() - last);
    auto& ordinal = ordinals[match.captured()];
    if (ordinal.isEmpty()) ordinal = QStringLiteral("#%1").arg(ordinals.size());
    normalized += ordinal;
    last = match.capturedEnd();
  }
  normalized += QStringView(text).mid(last);
  return QString::fromLatin1(QCryptographicHash::hash(normalized.toUtf8(), QCryptographicHash::Sha256).toHex().left(32));
}

QString brush_thumbnail_file_name(const QString& key, BrushThumbnailSize size, qreal dpr) {
  const auto logical = brush_thumbnail_logical_size(size);
  return QStringLiteral("%1-%2x%3@%4.png").arg(key).arg(logical.width()).arg(logical.height())
      .arg(int(std::lround(dpr * 100)));
}

struct BrushThumbnailStore::Job {
  std::vector<core::AppearanceEntry> strokes;
  BrushThumbnailSize size{};
  qreal dpr{1};
  QPointer<QObject> receiver;
  Ready ready;
};

BrushThumbnailStore& BrushThumbnailStore::shared() {
  // Owned by the application so its pool stops before Qt tears down.
  static QPointer<BrushThumbnailStore> store;
  if (!store) store = new BrushThumbnailStore;
  return *store;
}

BrushThumbnailStore::BrushThumbnailStore() : QObject(QCoreApplication::instance()) {
  pool_.setMaxThreadCount(std::max(2, QThread::idealThreadCount() / 2));
  directory_ = QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation))
      .filePath(QStringLiteral("brush-thumbnails/") + QString::fromLatin1(kStoreVersion));
  // Images stored by another build are shown at once and re-rendered later.
  const QFileInfo executable(QCoreApplication::applicationFilePath());
  stamp_ = QString::number(executable.lastModified().toMSecsSinceEpoch()) + u'-' + QString::number(executable.size());
}

BrushThumbnailStore::~BrushThumbnailStore() {
  pool_.clear();
  pool_.waitForDone();
}

void BrushThumbnailStore::defer_rendering() { rendering_ = false; }

void BrushThumbnailStore::start_rendering() {
  if (rendering_) return;
  rendering_ = true;
  auto deferred = std::move(deferred_);
  deferred_.clear();
  for (auto& work : deferred) work();
}

void BrushThumbnailStore::request(std::vector<core::AppearanceEntry> strokes, BrushThumbnailSize size, qreal dpr,
                                  QObject* receiver, Ready ready) {
  auto job = std::make_shared<Job>(Job{std::move(strokes), size, dpr, receiver, std::move(ready)});
  run(std::move(job));
}

void BrushThumbnailStore::prepare(std::vector<core::AppearanceEntry> strokes, BrushThumbnailSize size, qreal dpr) {
  run(std::make_shared<Job>(Job{std::move(strokes), size, dpr, {}, {}}));
}

QImage BrushThumbnailStore::cached(const QString& name) {
  const QMutexLocker lock(&mutex_);
  return images_.value(name);
}

void BrushThumbnailStore::remember(const QString& name, const QImage& image) {
  const QMutexLocker lock(&mutex_);
  if (image_bytes_ + std::size_t(image.sizeInBytes()) > kImageBudget) {
    images_.clear();
    image_bytes_ = 0;
  }
  images_.insert(name, image);
  image_bytes_ += std::size_t(image.sizeInBytes());
}

void BrushThumbnailStore::deliver(const std::shared_ptr<Job>& job, std::size_t index, const QImage& image) {
  if (!job->ready) return;
  QMetaObject::invokeMethod(this, [job, index, image] {
    if (job->receiver) job->ready(index, QPixmap::fromImage(image));
  }, Qt::QueuedConnection);
}

void BrushThumbnailStore::run(std::shared_ptr<Job> job) {
  for (std::size_t index = 0; index < job->strokes.size(); ++index) {
    pool_.start([this, job, index] {
      const auto key = brush_thumbnail_key(job->strokes[index]);
      if (key.isEmpty()) return;
      const auto name = brush_thumbnail_file_name(key, job->size, job->dpr);
      if (const auto image = cached(name); !image.isNull()) {
        deliver(job, index, image);
        return;
      }
      if (auto image = decode(ShippedThumbnails::get().find(name)); !image.isNull()) {
        image.setDevicePixelRatio(job->dpr);
        remember(name, image);
        deliver(job, index, image);
        return;
      }
      if (QImage image(QDir(directory_).filePath(name)); !image.isNull()) {
        image.setDevicePixelRatio(job->dpr);
        const bool current = image.text(QString::fromLatin1(kStampText)) == stamp_;
        remember(name, image);
        deliver(job, index, image);
        if (current) return;
      } else if (job->ready) {
        // Scale a stored variant of another pixel ratio until the exact one exists.
        for (const auto dpr : kStandIns) {
          const auto other = brush_thumbnail_file_name(key, job->size, dpr);
          auto stand_in = decode(ShippedThumbnails::get().find(other));
          if (stand_in.isNull()) stand_in = QImage(QDir(directory_).filePath(other));
          if (stand_in.isNull()) continue;
          const auto device = brush_thumbnail_logical_size(job->size) * job->dpr;
          stand_in = stand_in.scaled(device, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
          stand_in.setDevicePixelRatio(job->dpr);
          deliver(job, index, stand_in);
          break;
        }
      }
      QMetaObject::invokeMethod(this, [this, job, index, key] {
        auto work = [this, job, index, key] { pool_.start([this, job, index, key] { render(job, index, key); }); };
        if (rendering_) work();
        else deferred_.push_back(std::move(work));
      }, Qt::QueuedConnection);
    });
  }
}

void BrushThumbnailStore::render(std::shared_ptr<Job> job, std::size_t index, const QString& key) {
  const auto name = brush_thumbnail_file_name(key, job->size, job->dpr);
  auto image = brush_thumbnail_image(job->strokes[index], brush_thumbnail_logical_size(job->size), job->dpr);
  if (image.isNull()) return;
  image.setText(QString::fromLatin1(kStampText), stamp_);
  remember(name, image);
  if (QDir().mkpath(directory_)) {
    QSaveFile file(QDir(directory_).filePath(name));
    if (file.open(QIODevice::WriteOnly) && QImageWriter(&file, "png").write(image)) (void)file.commit();
  }
  deliver(job, index, image);
}

void BrushThumbnailStore::collect(std::vector<core::AppearanceEntry> strokes) {
  auto work = [this, strokes = std::move(strokes)]() mutable {
    pool_.start([this, strokes = std::move(strokes)] {
      QSet<QString> used;
      for (const auto& stroke : strokes) used.insert(brush_thumbnail_key(stroke));
      QDir directory(directory_);
      for (const auto& file : directory.entryList({QStringLiteral("*.png")}, QDir::Files))
        if (!used.contains(file.section(u'-', 0, 0))) (void)directory.remove(file);
    });
  };
  if (rendering_) work();
  else deferred_.push_back(std::move(work));
}

}  // namespace vecto::ui::windows
