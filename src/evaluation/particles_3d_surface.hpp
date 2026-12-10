#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
class Particle3DShapeCapture;

// Why an Avoid or Follow Surface (named `noun` in the message) cannot list `object`
// (particles-3d.md 7.4), or an empty string when it can: it must be a glTF model or a branch
// that outputs Solid meshes, and must not hold 3D particle objects.
[[nodiscard]] std::string particle_3d_surface_refusal(const Document& document, const Uuid& object, std::string_view noun);

// One object an Avoid or Follow Surface operator lists, over a frame build: its distance grid is read once
// while its shape is static, and at each step start while a node that shapes it is animated
// or runs a procedural clock. Moving, rotating or scaling the object itself never rebuilds
// the grid: the grid is in the object's own frame. A glTF model whose clip or keys pose it is a
// posable grid instead: its rig is read once, and each step only poses it (the GPU bakes it).
class Particle3DSurfaceSource final {
 public:
  // The grid of `object` as it is shaped at the frame `start`, with `resolution` cells along
  // its longest side; nullptr when it has no surface there or cannot be listed
  // (particle_3d_surface_refusal). For a posed glTF model `pose` receives the step's pose
  // (else nullptr). Throws when the object cannot be read.
  [[nodiscard]] std::shared_ptr<const Particle3DSurfaceGrid> grid(const Document& document, const Uuid& object,
      double start, double end, double fps, std::uint32_t resolution, std::unique_ptr<Particle3DShapeCapture>& capture,
      std::shared_ptr<const Particle3DSurfacePose>& pose);

 private:
  [[nodiscard]] std::shared_ptr<const Particle3DSurfaceGrid> model_grid(const Document& document, const Uuid& object,
      double start, std::uint32_t resolution) const;
  [[nodiscard]] std::shared_ptr<const Particle3DSurfaceGrid> posed_grid(const Document& document, const Uuid& object,
      double start, double end, std::uint32_t resolution, std::shared_ptr<const Particle3DSurfacePose>& pose);
  [[nodiscard]] std::shared_ptr<const Particle3DSurfaceGrid> solid_grid(const Document& document, const Uuid& object,
      double frame, std::uint32_t resolution, Particle3DShapeCapture* capture, const Document& authored) const;

  bool scanned_{}, refused_{}, model_{}, animated_{}, built_{};
  std::vector<Uuid> owners_;
  // The grid of a static object, and the resolution it was read with.
  std::shared_ptr<const Particle3DSurfaceGrid> still_;
  std::uint32_t still_resolution_{};
  // A posed model's last step: its pose words and step pose, shared while it holds still.
  std::shared_ptr<const Particle3DShapeSource> pose_words_;
  std::shared_ptr<const Particle3DSurfacePose> pose_;
};
} // namespace vecto::core
