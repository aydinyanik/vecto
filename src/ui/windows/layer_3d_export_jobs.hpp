#pragma once
// File > Export 3D Layer (docs/features/alembic.md section 14): exports one 3D Layer over its
// frame range as an Alembic file on a background thread, with the settings of the layer's Export
// tab. The canvas never waits on it; progress, Cancel and the result show in the Export tab and
// through the automation bridge.
#include "vecto/core/layer_3d_export_scene.hpp"

#include <QtCore/QString>
#include <QtCore/QStringList>

#include <cstdint>
#include <filesystem>
#include <memory>

namespace vecto::core { struct EditorServices; }

namespace vecto::ui::windows {
struct Layer3DExportStatus final {
  bool running{};
  bool succeeded{};       // The last export of this layer finished and published its file.
  std::size_t done{}, total{};
  QString message;        // Last stop reason or failure; empty while it went fine.
  QString path;           // The file the last export wrote (UTF-8).
  QStringList warnings;   // What the last finished export approximated or left out.
};

// Alembic output (vecto::alembic::Layer3DWriter), installed by builds that link Alembic: the
// widgets library does not.
class Layer3DExportSink {
 public:
  virtual ~Layer3DExportSink() = default;
  virtual void add(const core::Layer3DExportFrame&) = 0;
  virtual void finish() = 0;
};
using Layer3DExportFactory = std::unique_ptr<Layer3DExportSink> (*)(const std::filesystem::path&,
                                                                    const core::Layer3DExportHeader&);
void set_layer_3d_export_factory(Layer3DExportFactory) noexcept;
// Alembic is linked and the path tracer's gather is built in.
[[nodiscard]] bool layer_3d_export_available() noexcept;

class Layer3DExportJobs final {
 public:
  static Layer3DExportJobs& instance();
  Layer3DExportJobs(const Layer3DExportJobs&) = delete;
  Layer3DExportJobs& operator=(const Layer3DExportJobs&) = delete;
  // UI thread. Returns an error message, or empty when the export was queued. `layer` is the
  // 3D Layer's owner; an existing `file` is replaced when the export finishes.
  QString start(core::EditorServices&, const core::Uuid& layer, const std::filesystem::path& file);
  void cancel(const core::Uuid& layer);
  [[nodiscard]] Layer3DExportStatus status(const core::Uuid& layer);
  // Advances on progress and completion, for refreshing displays.
  [[nodiscard]] std::uint64_t generation() const;

 private:
  Layer3DExportJobs();
  ~Layer3DExportJobs();
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace vecto::ui::windows
