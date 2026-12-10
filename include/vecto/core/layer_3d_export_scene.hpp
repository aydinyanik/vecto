#pragma once
// One frame of a 3D Layer as File > Export 3D Layer writes it (docs/features/alembic.md
// section 14): framework-free and writer-neutral. Every position and matrix is in Vecto's
// artboard space (document pixels, Y down, +Z away from the front camera); the writer
// converts to the export's units and up axis.
#include "vecto/core/camera_intent.hpp"
#include "vecto/core/layer_3d_export.hpp"
#include "vecto/core/spatial.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace vecto::core {
// A named per-point (or per-curve-vertex) value: 1 float, 3 floats (a vector or, with `color`,
// an RGB colour), or 4 floats (a quaternion x, y, z, w; with `color` RGBA).
struct Layer3DExportAttribute final {
  std::string name;
  unsigned components{1};
  bool color{};
  bool vector{};  // Directions: rotated with the up axis, never scaled (velocity: scaled).
  bool scaled{};  // Lengths: multiplied by the unit scale.
  std::vector<float> values;
};
struct Layer3DExportMesh final {
  std::vector<std::array<float, 3>> positions;
  std::vector<std::uint32_t> triangles;  // Three indices per face, counter-clockwise from outside.
  // Face-varying (one per triangle corner) when present.
  std::vector<std::array<float, 3>> normals;
  std::vector<std::array<float, 2>> uvs;
  std::vector<std::array<float, 4>> colors;  // Linear RGBA.
  std::string material;                      // Face set name; empty: none.
};
struct Layer3DExportPoints final {
  std::vector<std::array<float, 3>> positions;
  std::vector<std::uint64_t> ids;
  std::vector<std::array<float, 3>> velocities;  // Pixels per second; empty: none.
  std::vector<float> widths;                     // Diameters in pixels; empty: none.
  std::vector<Layer3DExportAttribute> attributes;
};
struct Layer3DExportCurves final {
  std::vector<std::int32_t> counts;  // Vertices per curve.
  std::vector<std::array<float, 3>> positions;
  std::vector<float> widths;  // Per vertex, pixels; empty: none.
  std::vector<Layer3DExportAttribute> attributes;  // Per vertex.
};
struct Layer3DExportCamera final {
  CameraIntent lens;
  CameraIntrinsics intrinsics;  // What Vecto renders: the gate fitted to the artboard.
  double width{}, height{};     // Artboard pixels.
};

enum class Layer3DExportNodeKind : std::uint8_t { null, camera, mesh, points, curves };
struct Layer3DExportNode final {
  // Unique among the frame's nodes; stable across frames for the same object. `parent` names
  // another node of the frame, empty for the layer root.
  std::string key, parent, name;
  Layer3DExportNodeKind kind{Layer3DExportNodeKind::null};
  SpatialMatrix local;  // Parent space from node space.
  bool visible{true};
  std::string role;  // What a null stands for: "light", "card", "gaussian_splat", "shadow_catcher", "group".
  std::optional<Layer3DExportCamera> camera;
  std::optional<Layer3DExportMesh> mesh;
  std::optional<Layer3DExportPoints> points;
  std::optional<Layer3DExportCurves> curves;
};
struct Layer3DExportFrame final {
  std::int64_t frame{};
  double seconds{};
  std::vector<Layer3DExportNode> nodes;  // Parents before their children.
};
struct Layer3DExportHeader final {
  std::string layer_name;
  double fps{24};
  std::int64_t first_frame{};
  Layer3DExportSettings settings;
};
}  // namespace vecto::core
