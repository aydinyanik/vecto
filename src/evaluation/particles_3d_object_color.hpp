#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/particles_3d_frame.hpp"
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace vecto::core {
struct DrawItem;
struct EvaluatedAppearanceEntry;
class ContentHasher;
// Object-mode Inherit Color (4.2), static: colours are read once from the source as it is when
// the table is built. Linear colours travel as halves: red | green << 16, blue | alpha << 16.
[[nodiscard]] std::array<std::uint32_t,2> particle_3d_half_color(const std::array<float,4>& linear) noexcept;
// The colour of one glTF surface (a node's primitive): its resolved Material's constant Base
// Color. Graph textures are not sampled yet (shader-graph.md SG-005); `texture` stays empty.
struct Particle3DPartColor final {
  std::array<float,4> factor{1,1,1,1};
  std::shared_ptr<const Particle3DTexels> texture;
  std::array<float,6> transform{1,0,0,0,1,0};
  unsigned uv{};
  std::uint32_t wrap_s{10497}, wrap_t{10497};
  bool linear{true};
};
// Per node of the model `image` (empty for nodes without a mesh), per primitive.
[[nodiscard]] std::vector<std::vector<Particle3DPartColor>> particle_3d_model_colors(const Document&, const ImageIntent& image);
void hash_particle_3d_color(ContentHasher&, const Particle3DPartColor&);
// Appends a colour block (kParticleObjectColorWords) to `table`, registering its texture, and
// returns its offset; the caller appends the part's vertices with particle_3d_color_vertex.
std::uint32_t particle_3d_color_block(Particle3DShapeSource& table, const Particle3DPartColor&);
void particle_3d_color_vertex(std::vector<std::uint32_t>& out, const std::array<float,2>& uv, const std::array<float,4>& color);
// The linear colour of `color` (any space), alpha kept.
[[nodiscard]] std::array<float,4> particle_3d_linear_color(const Color& color) noexcept;
// The paint a 2D Object source's Fill (its top fill) or Stroke (its top stroke) entries take
// from a captured item, falling back to the other kind; none without either.
struct Particle3DPaint final {
  std::shared_ptr<const std::vector<DrawItem>> items;
  std::size_t item{};
  const EvaluatedAppearanceEntry* entry{};
  bool uniform{true}; // One colour everywhere (a solid paint).
};
[[nodiscard]] Particle3DPaint particle_3d_item_paint(const std::shared_ptr<const std::vector<DrawItem>>& items,
    std::size_t item, bool stroke);
// The paint colour at `point` of the item's path, `along` (0..1) its contour for along-curve
// gradients; white without paint.
[[nodiscard]] std::array<float,4> particle_3d_paint_color(const Particle3DPaint&, Point point, double along);
} // namespace vecto::core
