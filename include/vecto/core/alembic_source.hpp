#pragma once
#include "vecto/core/camera_intent.hpp"
#include <array>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
using AlembicMatrix = std::array<double, 16>;
inline constexpr AlembicMatrix kAlembicIdentity{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
enum class AlembicOperationKind { translate, scale, rotate, rotate_x, rotate_y, rotate_z, matrix };
enum class AlembicSchema { other, xform, camera };
struct AlembicOperation final {
  AlembicOperationKind kind{};
  unsigned hint{};
  std::vector<double> channels; // Degrees remain unwrapped; matrix channels are column-vector convention.
};
struct AlembicTransformSample final {
  double seconds{};
  bool inherits{true};
  AlembicMatrix matrix{kAlembicIdentity};
  std::vector<AlembicOperation> operations;
};
struct AlembicCameraSample final { double seconds{}; CameraIntent lens; };
struct AlembicVisibilitySample final { double seconds{}; int value{-1}; };
struct AlembicSourceNode final {
  std::string path;
  AlembicSchema schema{AlembicSchema::other};
  std::optional<std::size_t> parent;
  std::vector<AlembicTransformSample> transforms;
  std::vector<AlembicCameraSample> cameras;
  std::vector<AlembicVisibilitySample> visibility;
};
// Immutable, bounded extraction. No SDK objects, open files, geometry or authored keys.
// Shared ownership pins the revision for document history and frozen render jobs.
struct AlembicSource final {
  std::string fingerprint;
  std::vector<AlembicSourceNode> nodes; // Required camera ancestors, parent before child.
  double start_seconds{}, end_seconds{};
  std::size_t bytes{};
};
struct AlembicPose final {
  AlembicMatrix matrix{kAlembicIdentity}; // Reference-relative spatial basis, in logical pixels.
  CameraIntent lens;
  bool visible{true};
  std::string diagnostic;
};
// Initial linked-camera checkpoint uses Y-up, centimeters and unit-rate playback.
// Interpretation/timing authoring is introduced with the Source controls checkpoint.
[[nodiscard]] AlembicPose sample_alembic_pose(const AlembicSource&, std::size_t node, double seconds);
} // namespace vecto::core
