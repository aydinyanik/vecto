#pragma once
#include "vecto/core/gltf_source.hpp"
#include "vecto/core/surface_material.hpp"
#include <QtCore/QCache>
#include <QtCore/QObject>
#include <QtCore/QThreadPool>
#include <QtGui/QImage>
#include <functional>
namespace vecto::ui::windows {
// Same bounded image-cache / owned worker / queued delivery pattern as FileThumbnails.
// One admitted job, no work queue: callers retry only currently visible chips on idle.
class MaterialThumbnailStore final : public QObject {
 public:
  explicit MaterialThumbnailStore(QObject* parent=nullptr);
  ~MaterialThumbnailStore() override;
  // `material` is resolved for the current frame: a Material graph's look and program
  // (shader_graph_resolve.hpp), else its fixed slots.
  static QString key(const core::ResolvedSurfaceMaterial& material, const QString& revision);
  QImage lookup(const QString& key) const;
  void request(QString key, core::ResolvedSurfaceMaterial);
  bool busy() const noexcept { return busy_; }
  int bytes() const noexcept { return images_.totalCost(); }
  static constexpr int byte_limit=4*1024*1024;
  std::function<void(QString)> failed;
 private:
  QThreadPool pool_;
  QCache<QString,QImage> images_{byte_limit};
  QCache<QString,QString> failures_{128};
  bool busy_{};
};
}
