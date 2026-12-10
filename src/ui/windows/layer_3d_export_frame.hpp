#pragma once
// File > Export 3D Layer (docs/features/alembic.md section 14): what one evaluated frame of a 3D
// Layer exports, gathered like the path tracer gathers it. Built only with the path tracer
// (VECTO_HAS_SOLID_RENDER); layer_3d_export_jobs.cpp runs it on its worker thread.
#include "vecto/core/layer_3d_export_scene.hpp"

#include <memory>
#include <unordered_set>
#include <string>
#include <vector>

namespace vecto::core {
class Document;
struct EvaluatedScene;
}  // namespace vecto::core

namespace vecto::ui::windows {
class Layer3DExportCollector final {
 public:
  // `hidden`: objects the export made visible for Visible Only off; they export hidden.
  Layer3DExportCollector(core::Uuid layer, core::Layer3DExportSettings, std::unordered_set<core::Uuid> hidden);
  ~Layer3DExportCollector();
  Layer3DExportCollector(const Layer3DExportCollector&) = delete;
  Layer3DExportCollector& operator=(const Layer3DExportCollector&) = delete;
  // One frame from its evaluated scene and sampled document. Throws std::runtime_error when the
  // layer is not drawn on the frame.
  [[nodiscard]] core::Layer3DExportFrame collect(const core::EvaluatedScene&, const core::Document& sampled,
                                                 std::int64_t frame, double seconds);
  // Notes for the finished export: what was approximated or left out (each once).
  [[nodiscard]] const std::vector<std::string>& warnings() const noexcept;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace vecto::ui::windows
