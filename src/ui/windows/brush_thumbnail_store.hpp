#pragma once
#include "vecto/core/appearance.hpp"
#include <QtCore/QHash>
#include <QtCore/QMutex>
#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtCore/QSize>
#include <QtCore/QThreadPool>
#include <QtGui/QImage>
#include <QtGui/QPixmap>
#include <functional>
#include <vector>

namespace vecto::ui::windows {

// The two library thumbnail layouts: the Brushes panel tile and the compact
// preset selectors (dual brush, pattern end tiles).
enum class BrushThumbnailSize { panel, selector };
QSize brush_thumbnail_logical_size(BrushThumbnailSize size);

// Content identity of a brush for thumbnails: its authoritative encoding with
// regenerated ids normalized, so equal brushes share one image across sessions.
// Worker-safe.
QString brush_thumbnail_key(const core::AppearanceEntry& stroke);
// Shipped and stored file name of one thumbnail variant.
QString brush_thumbnail_file_name(const QString& key, BrushThumbnailSize size, qreal dpr);

// Brush thumbnails are rendered when brush content is first seen (a preset is
// created, modified or imported) and persisted, so later launches only load
// them. Built-in presets ship pre-rendered as resources. Lookups never wait:
// results arrive on the UI thread through the requester's callback.
class BrushThumbnailStore final : public QObject {
 public:
  using Ready = std::function<void(std::size_t index, const QPixmap& thumbnail)>;
  static BrushThumbnailStore& shared();
  ~BrushThumbnailStore() override;

  // Delivers each stroke's thumbnail to `ready` on the UI thread while `receiver`
  // lives. Unknown content is rendered and persisted; a stored image of another
  // pixel ratio stands in until the exact variant is rendered.
  void request(std::vector<core::AppearanceEntry> strokes, BrushThumbnailSize size, qreal dpr,
               QObject* receiver, Ready ready);
  // Renders and persists missing variants without delivering them, so surfaces
  // opened later find their thumbnails already stored.
  void prepare(std::vector<core::AppearanceEntry> strokes, BrushThumbnailSize size, qreal dpr);
  // The application defers rendering until its first presented frame; loading
  // stored thumbnails never waits.
  void defer_rendering();
  void start_rendering();
  // Deletes stored thumbnails whose content no library preset uses any more.
  void collect(std::vector<core::AppearanceEntry> strokes);

 private:
  struct Job;
  BrushThumbnailStore();
  void run(std::shared_ptr<Job> job);
  void render(std::shared_ptr<Job> job, std::size_t index, const QString& key);
  void deliver(const std::shared_ptr<Job>& job, std::size_t index, const QImage& image);
  QImage cached(const QString& name);
  void remember(const QString& name, const QImage& image);

  QThreadPool pool_;
  QMutex mutex_;
  QHash<QString, QImage> images_;  // File name → image; guarded by mutex_.
  std::size_t image_bytes_{};
  std::vector<std::function<void()>> deferred_;  // UI thread only.
  bool rendering_{true};
  QString directory_, stamp_;
};

}  // namespace vecto::ui::windows
