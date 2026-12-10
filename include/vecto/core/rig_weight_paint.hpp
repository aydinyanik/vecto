#pragma once
#include "vecto/core/rig_binding_weights.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace vecto::core {

// Add and Subtract move the active Bone's weight; Smooth averages every Bone's.
enum class RigWeightPaintMode : std::uint8_t { add, subtract, smooth };

// One dab in the binding's rest space; the radius is in the same units.
struct RigWeightDab final {
  Point center;
  double radius{24.0};
  double hardness{0.5};
  double strength{1.0};  // Per-stroke cap for Add/Subtract; effect amount for Smooth.
  double flow{1.0};      // Fraction of the remaining effect each dab deposits.
};

// A weight stroke edits one part relative to its weights when the stroke began,
// on a dense lattice at the part's finest grid level. Weights stay normalized:
// the active Bone gets exactly the painted value and the other Bones, with the
// share that holds still, scale to fill the rest. Lowering a Bone that has no
// other Bone beside it leaves that share at rest. A `bone` equal to the part's
// Bone count paints its Delta Mush mask instead, on its own: an unpainted mask
// starts at full strength. With a `mirror_bone`, mirror_dab paints that Bone in the
// same stroke: both Bones keep what was painted, and they share a node they both reach.
class RigWeightStroke final {
 public:
  RigWeightStroke(const RigPartWeights& part, std::size_t bone, RigWeightPaintMode mode,
                  std::optional<std::size_t> mirror_bone = std::nullopt);

  // False when the part has no weights to edit (Rebind weights it).
  [[nodiscard]] bool valid() const noexcept { return columns_ > 0; }
  [[nodiscard]] RigWeightPaintMode mode() const noexcept { return mode_; }
  [[nodiscard]] std::size_t bone() const noexcept { return bone_; }
  [[nodiscard]] bool mush() const noexcept { return bone_ == base_.bones.size(); }

  void dab(const RigWeightDab& dab);
  // A dab on the stroke's mirrored side: its mirror Bone, or as dab() where the mirrored
  // side is the same channel (a Bone on the mirror line, the mask, Smooth).
  void mirror_dab(const RigWeightDab& dab);
  // Overwrites this part's nodes on the destination side (right of `axis` when
  // `to_right`) with `source(reflected node)`, each Bone taking its partner's value.
  // Nodes whose reflection has no artwork keep their weights. The mask reads the mask.
  void mirror_from(double axis, bool to_right, std::span<const std::optional<std::size_t>> partners,
                   const std::function<const RigPartWeights*(Point)>& source);
  // Exact assignment: the active Bone becomes `value` inside each stamp's hardness,
  // fading to unchanged at its radius. No stamps assign the whole part.
  void assign(double value, std::span<const RigWeightDab> stamps);

  // The part with the edited tiles written back.
  [[nodiscard]] RigPartWeights result() const;

 private:
  struct Box final { std::int32_t i0, j0, i1, j1; };
  [[nodiscard]] Point position(std::int32_t i, std::int32_t j) const noexcept;
  [[nodiscard]] std::size_t index(std::int32_t i, std::int32_t j) const noexcept {
    return std::size_t(j) * std::size_t(columns_) + std::size_t(i);
  }
  [[nodiscard]] std::optional<Box> box(Point center, double radius) const noexcept;
  [[nodiscard]] double sample(const std::vector<float>& values, Point at) const noexcept;
  // Sets an active Bone at a node and rebalances the others from the stroke's base.
  void set_active(std::size_t node, double value) { set_active(node, bone_, value); }
  void set_active(std::size_t node, std::size_t bone, double value);
  void paint_channel(const RigWeightDab& dab, std::size_t bone, std::vector<float>& coverage);
  void touch(const Box& box);

  RigPartWeights base_;
  std::size_t bone_;
  RigWeightPaintMode mode_;
  std::optional<std::size_t> mirror_bone_;
  std::int32_t level_{};
  std::int32_t tile_x0_{}, tile_y0_{}, tiles_x_{}, tiles_y_{};
  std::int32_t columns_{}, rows_{};
  double cell_{1};
  std::vector<std::vector<float>> start_, values_;  // [bone][node], then the mush mask
  std::vector<float> coverage_, mirror_coverage_;
  std::vector<std::uint8_t> dirty_;  // per tile
};
}  // namespace vecto::core
