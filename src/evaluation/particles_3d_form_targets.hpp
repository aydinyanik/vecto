#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/particles_3d.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include "particles_3d_object_branch.hpp"
#include "particles_3d_shape_source.hpp"
#include <cstdint>
#include <memory>
#include <optional>

namespace vecto::core {
// Form targets (particles-3d.md 7.4): the tables a Form's Operation reads from its nested shapes
// and from each listed Solid or glTF model, and the share of the particles each one gets.

// Which table of the nested shapes `operation` reads: 0 Fill (Surface), 1 Stroke (Edges), 2 the
// nested shapes' centres (Polygon Centers), 3 their anchor points (the Vertices Operations).
[[nodiscard]] int particle_3d_form_shape_kind(Particle3DFormOperation operation) noexcept;

// The table of the nested shapes of `form` that `operation` reads, as `document` holds them (see
// particle_3d_shape_source and particle_3d_shape_points), with paint colours. Same contract.
[[nodiscard]] std::shared_ptr<const Particle3DShapeSource> particle_3d_form_shapes(const Document& document,
    const Uuid& form, Particle3DFormOperation operation, const std::shared_ptr<const Particle3DShapeSource>& previous,
    std::size_t maximum_bytes, const Particle3DShapeContext& context);

// The share of a Form's particles `table` gets under `operation`: for Surface the area and for
// Edges the length of its entries in document pixels, its frame's unit being `scale` document
// pixels long; for the counting Operations its entry count.
[[nodiscard]] float particle_3d_form_weight(const Particle3DShapeSource& table, Particle3DFormOperation operation,
    double scale);

// One listed object of a Form over a frame build: a Solid or 2D branch read as an Object source
// (Particle3DObjectBranch), or a glTF model at rest with its pose for each step.
class Particle3DFormObject final {
 public:
  struct Read final {
    std::shared_ptr<const Particle3DShapeSource> table, pose; // `pose` is null for a flat 2D table.
  };
  // The tables of `object` for the step [start, end) in document seconds under `operation`, with
  // material colours; nullopt when it has nothing to form on (a glTF model still loading, a
  // Gaussian splat capture, a 2D branch under a Vertices Operation). Throws as the Object source
  // readers do.
  [[nodiscard]] std::optional<Read> read(const Document& document, const Uuid& object, Particle3DFormOperation operation,
      double start, double end, double fps, std::size_t maximum_bytes, std::unique_ptr<Particle3DShapeCapture>& capture);

 private:
  Particle3DObjectBranch branch_;
  std::shared_ptr<const Particle3DShapeSource> pose_;
};
} // namespace vecto::core
