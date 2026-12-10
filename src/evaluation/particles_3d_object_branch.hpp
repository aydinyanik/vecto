#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/particles_3d.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include "particles_3d_object_volume.hpp"
#include "solid/geometry/solid_mesh.hpp"
#include "vecto/core/parametric_3d.hpp"
#include <array>
#include <memory>
#include <optional>
#include <vector>

namespace vecto::core {
class ContentHasher;
class Particle3DShapeCapture;
struct CanonicalPath;
struct SolidIntent;
struct ResolvedSurfaceMaterial;
// One Solid fill of a branch: its evaluated path, its Solid tag (owned by the document it was
// read from), the matrix from the path's frame to the branch root's, and for a parametric 3D
// primitive its parameters (its path is then only the footprint rectangle).
struct Particle3DSolidPiece final {
  std::shared_ptr<const CanonicalPath> path;
  const SolidIntent* solid{};
  SpatialMatrix local;
  std::shared_ptr<const Parametric3DIntent> parametric;
  // A parametric 3D primitive's resolved Material tag: its colour replaces the Solid's.
  std::shared_ptr<const ResolvedSurfaceMaterial> surface;
};
// The linear colour `piece` renders with: its Material's base colour for a 3D primitive,
// else its Solid's material colour.
[[nodiscard]] std::array<float,4> particle_3d_solid_piece_color(const Particle3DSolidPiece& piece);
// The mesh of `piece` in its path's frame, as the Solid renderer draws it: a parametric 3D
// primitive's procedural mesh, else the Solid's mesh of its fill at `tolerance`. Throws
// std::runtime_error when the mesh cannot be built.
[[nodiscard]] solid::Mesh particle_3d_solid_piece_mesh(const Particle3DSolidPiece& piece, double tolerance);
// The Solid fills the branch `root` outputs, evaluated at `frame`, in `root`'s own frame;
// nullopt when `root` has no placement. Throws when the branch cannot be captured.
[[nodiscard]] std::optional<std::vector<Particle3DSolidPiece>> particle_3d_solid_pieces(const Document& document,
    const Uuid& root, double frame, Particle3DShapeCapture* capture, const Document* authored);
// Adds what shapes the mesh of `piece` to `hash`: its outline, the Solid's geometry settings or
// its parametric 3D parameters, its material colour with `inherit_color`, and its placement in
// the branch.
void hash_particle_3d_solid_piece(ContentHasher& hash, const Particle3DSolidPiece& piece, bool inherit_color);
// The nearest ancestor of `root` (not `root` itself) with a Solid tag, which Solids below
// `root` inherit.
[[nodiscard]] std::optional<Uuid> particle_3d_solid_ancestor(const Document&, const Uuid& root);
// True when the Object source `root` (4.2) births on Solid meshes: `root` or an ancestor carries
// a Solid tag, or something below it does.
[[nodiscard]] bool particle_3d_solid_branch(const Document&, const Uuid& root);
// The kind-3 table of the Solid meshes the branch `root` outputs, in `root`'s own frame (the run
// places it), evaluated at `frame`: Surface over the mesh triangles by area, Edges along its
// sharp edges (faces meeting at more than 30 degrees, and open boundaries) by length, Vertices
// on each mesh vertex equally, Volume inside each Solid's mesh as `volume` fills it. Items
// without a Solid in a mixed branch do not birth. Returns
// `previous` when the meshes are unchanged, nullptr without anything to birth on; throws when
// the table would exceed `maximum_bytes` or the branch cannot be captured. With `inherit_color`
// every vertex carries its Solid's material colour.
[[nodiscard]] std::shared_ptr<const Particle3DShapeSource> particle_3d_solid_source(const Document& document,
    const Uuid& root, Particle3DObjectEmit emit, const Particle3DObjectVolume& volume, bool inherit_color, double frame,
    const std::shared_ptr<const Particle3DShapeSource>& previous,
    std::size_t maximum_bytes, Particle3DShapeCapture* capture, const Document* authored);

// One Object-mode emitter's picked 2D branch or Solid (not a glTF model) over a frame build:
// read once while static, sampled at each step start while any node it reads is animated (or
// runs a procedural clock). `last` is the latest table (seeded from a retained history), so
// unchanged geometry keeps its table and a static evaluated branch continues a history with it.
class Particle3DObjectBranch final {
 public:
  // The table for births from `seconds`: Shape kind 0 (Surface, or Volume on its area) or 1
  // (Edges) for a plain 2D branch, kind 3 for Solids; nullptr when nothing births (Vertices on
  // a 2D branch: later). With `inherit_color` it carries the source's colours (4.2).
  [[nodiscard]] std::shared_ptr<const Particle3DShapeSource> source(const Document& document, const Uuid& root,
      Particle3DObjectEmit emit, const Particle3DObjectVolume& volume, bool inherit_color, double seconds, double fps,
      std::size_t maximum_bytes, std::unique_ptr<Particle3DShapeCapture>& capture);
  std::shared_ptr<const Particle3DShapeSource> last;

 private:
  [[nodiscard]] std::shared_ptr<const Particle3DShapeSource> build(const Document& document, const Uuid& root,
      Particle3DObjectEmit emit, const Particle3DObjectVolume& volume, bool inherit_color, double frame,
      std::size_t maximum_bytes, Particle3DShapeCapture* capture, const Document& authored) const;
  bool scanned_{}, animated_{}, evaluated_{}, solid_{};
  // A Global swatch the source colours link to has keys: Inherit Color births sample it.
  bool swatch_animated_{};
  std::vector<Uuid> owners_;
  // Per Object Emit, without and with Inherit Color.
  std::array<std::shared_ptr<const Particle3DShapeSource>, 8> still_;
  std::array<bool, 8> built_{};
  std::array<Particle3DObjectVolume, 8> still_volume_{};
};
} // namespace vecto::core
