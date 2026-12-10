#pragma once
#include "vecto/core/canonical_path.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace vecto::core {
class Document;
struct EvaluatedScene;
struct ImagePixels;
struct PaintRaster;
struct RasterWarpMesh;

// A part's weights as premultiplied RGBA, one texel per weight node. In rainbow
// mode only alpha matters: it is the weight, and any nonzero weight stays nonzero.
struct RigWeightTexture final {
  std::int32_t width{}, height{};
  std::vector<std::array<std::uint8_t, 4>> rgba;
};

// An image or paint cel of a part, as evaluated: the overlay takes its alpha from it.
struct RigWeightOverlayRaster final {
  Uuid owner, source;
  std::string image_key;
  std::shared_ptr<const ImagePixels> image;
  std::shared_ptr<const PaintRaster> paint;
  std::shared_ptr<const RasterWarpMesh> warp;
  Rect local_bounds{};
  AffineTransform world_matrix{};
  friend bool operator==(const RigWeightOverlayRaster&, const RigWeightOverlayRaster&) = default;
};

// Weights of one bound part on the posed artwork, in world space. The part's own
// coverage (`clip` and `rasters`) shapes the overlay, which replaces its colors:
// `weights` over a lattice of triangles, and the unweighted pattern everywhere else.
struct RigWeightOverlayMesh final {
  std::vector<Point> positions;
  std::vector<Point> texels;  // where each position samples `weights`, in texels
  std::vector<std::uint16_t> indices;
  std::shared_ptr<const RigWeightTexture> weights;
  bool rainbow{};  // weights are one value through the rainbow, not colors to mix
  double opacity{1};
  std::shared_ptr<const CanonicalPath> clip;  // vector artwork in world space
  std::vector<RigWeightOverlayRaster> rasters;
  friend bool operator==(const RigWeightOverlayMesh&, const RigWeightOverlayMesh&) = default;
};

// The overlay color of a binding's `index`-th Bone (ARGB, opaque).
[[nodiscard]] std::uint32_t rig_weight_bone_color(std::size_t index) noexcept;

// Every weighted part of `binding` as posed in `sampled` and shown in `scene`, at
// `opacity`. With `active` (a Bone index, while painting weights) only that Bone's
// weight shows, as a rainbow from low to full; one past the last Bone shows the Delta
// Mush mask the same way. Without it, the Bones' colors mix by weight.
[[nodiscard]] std::vector<RigWeightOverlayMesh> rig_weight_overlay(const Document& sampled, const EvaluatedScene& scene,
                                                                   const Uuid& binding,
                                                                   std::optional<std::size_t> active = std::nullopt,
                                                                   double opacity = 1.0);

// One row of a binding's Bones as a tree, like the Object Manager: a Bone sits under
// its nearest ancestor that is also in `bones`. Rows are in document order.
struct RigWeightBoneRow final {
  std::size_t bone{};  // index into `bones`
  std::int32_t depth{};
  bool last_sibling{};
  // Bit n: the ancestor at depth n + 1 has a later sibling, so its line continues here.
  std::uint32_t continuing{};
  friend bool operator==(const RigWeightBoneRow&, const RigWeightBoneRow&) = default;
};
[[nodiscard]] std::vector<RigWeightBoneRow> rig_weight_bone_tree(const Document& document, std::span<const Uuid> bones);
}  // namespace vecto::core
