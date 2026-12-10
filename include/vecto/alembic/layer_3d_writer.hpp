#pragma once
#include "vecto/core/layer_3d_export_scene.hpp"

#include <filesystem>
#include <memory>

namespace vecto::alembic {
// File > Export 3D Layer as one Ogawa archive (docs/features/alembic.md section 14). A top
// transform named after the layer holds a transform per exported node with its shape: a camera,
// a polygon mesh, points or linear curves, or nothing (a null). Converts Vecto's artboard space
// (Y down, +Z away from the camera, document pixels) to the settings' up axis and units.
// Objects are created when they first appear and keep their last sample, hidden, on frames
// they are absent. Written to a temporary file and renamed on finish(); the destructor of an
// unfinished writer removes it. Throws std::runtime_error on failure.
class Layer3DWriter final {
 public:
  Layer3DWriter(std::filesystem::path path, const core::Layer3DExportHeader&);
  ~Layer3DWriter();
  Layer3DWriter(const Layer3DWriter&) = delete;
  Layer3DWriter& operator=(const Layer3DWriter&) = delete;
  // Frames in increasing order, one per document frame from the header's first frame.
  void add(const core::Layer3DExportFrame&);
  void finish();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace vecto::alembic
