#pragma once
#include "vecto/core/document_primitives.hpp"
#include "vecto/core/optical_flow_analysis.hpp"
#include "vecto/core/optical_flow_field.hpp"
#include <memory>
#include <optional>
namespace vecto::core {
class Document;
struct EvalContext;
struct FieldIntent;
// Prepared once per evaluation: the analysis grid of the referenced video at the
// evaluated time and the maps between the owner, the image and the grid. The
// sampler does no decoding or analysis.
struct PreparedOpticalFlowField final {
  std::shared_ptr<const OpticalFlowGrid> grid; // null: outside the clip or not analyzed yet
  AffineTransform owner_to_image;
  Rect bounds; // image-local rectangle, centered on the image origin
  bool valid{}; // a video source with an invertible placement
  // Grid-cell displacement to owner-local units (column-major 2x2).
  std::array<double, 4> cell_to_owner{};
  double cell_source_pixels{1}; // source pixels per grid cell (Deadzone)
  double time_scale{1};         // source frames per sampled frame
  Point raster_density{};       // analysis cells crossed by one owner-space unit on each axis
  OpticalFlowFieldSettings settings;
  OpticalFlowMap map{OpticalFlowMap::forward}; // Accumulated indexing, Auto resolved for the consumer
  friend bool operator==(const PreparedOpticalFlowField&, const PreparedOpticalFlowField&) = default;
};
[[nodiscard]] PreparedOpticalFlowField prepare_optical_flow_field(const EvalContext&, const Document&,
    AffineTransform owner_inverse, const FieldIntent&, double frame);
struct OpticalFlowFieldSample final {
  Point motion;      // owner-local units per sampled frame, Gain applied
  double confidence{};
};
// True where the point lies on the source image.
[[nodiscard]] bool optical_flow_field_contains(const PreparedOpticalFlowField&, Point owner_position) noexcept;
// Nullopt outside the source image (the shared no-influence sentinel).
[[nodiscard]] std::optional<OpticalFlowFieldSample> sample_optical_flow_field(
    const PreparedOpticalFlowField&, Point owner_position) noexcept;
// The largest |movement| per owner-local axis the sampler returns at this frame:
// bilinear samples stay within the cells' values (camera terms are affine), and
// Deadzone and Lost Content only shrink them.
[[nodiscard]] Point optical_flow_field_extent(const PreparedOpticalFlowField&) noexcept;
// The 0-1 Field signal of the selected Output.
[[nodiscard]] double optical_flow_output(const OpticalFlowFieldSettings&, const OpticalFlowFieldSample&) noexcept;
// Each component as a 0-1 signal across a Vector2 layer's Low-High range, so the
// layer reproduces the movement in document units, limited to that range.
[[nodiscard]] Point optical_flow_vector_signal(const OpticalFlowFieldSample&, Point low, Point high) noexcept;
} // namespace vecto::core
