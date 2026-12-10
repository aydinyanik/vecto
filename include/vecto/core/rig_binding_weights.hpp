#pragma once
#include "vecto/core/paint_field.hpp"
#include "vecto/core/rig_binding_intent.hpp"

#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace vecto::core {

// Weights of one bound part (the node its draw items come from) over its rest
// shape, in the binding's space: one Paint Field grid per binding Bone, in route
// order. Values total at most 1 (a larger total is normalized when sampled); the
// share below 1 holds the point still, so a zero total leaves it where it is.
// Topology edits and compatible cel swaps keep them valid.
// Delta Mush adds a painted mask (empty: full strength everywhere) and the part's
// rest coverage, captured with its automatic weights, through which smoothing
// spreads (empty: everywhere).
struct RigPartWeights final {
  Uuid part;
  std::vector<PaintFieldGrid> bones;
  PaintFieldGrid mush;
  PaintFieldGrid coverage;
  friend bool operator==(const RigPartWeights&, const RigPartWeights&) = default;
};

// A part's weights flattened onto its finest lattice, keeping the four strongest
// Bones per node: constant-cost sampling. Derived, never saved.
struct RigWeightLattice final {
  struct Node final {
    std::array<std::uint8_t, 4> bone{};
    std::array<float, 4> weight{};
  };
  Point origin{};
  double cell{1};
  std::int32_t columns{}, rows{};
  std::vector<Node> nodes;
};

struct RigBindingWeights final {
  std::vector<RigPartWeights> parts;
  // Derived from parts by make_rig_binding_weights.
  std::vector<std::shared_ptr<const RigWeightLattice>> lattices;
  std::uint64_t fingerprint{};
  [[nodiscard]] const RigPartWeights* part(const Uuid& id) const noexcept;
  [[nodiscard]] const RigWeightLattice* lattice(const RigPartWeights& part) const noexcept;
  friend bool operator==(const RigBindingWeights& a, const RigBindingWeights& b) { return a.parts == b.parts; }
};

// Finishes the derived lattices and fingerprint.
[[nodiscard]] std::shared_ptr<const RigBindingWeights> make_rig_binding_weights(std::vector<RigPartWeights> parts);

// The weights with one part replaced or added (matched by id); the other parts
// keep their lattices.
[[nodiscard]] std::shared_ptr<const RigBindingWeights> replace_rig_part_weights(const RigBindingWeights& weights,
                                                                                RigPartWeights part);

// The weights with their parts renamed in order (`parts` has one id per part), sharing
// the lattices; live symmetry gives a mirrored binding its partner's paint this way.
[[nodiscard]] std::shared_ptr<const RigBindingWeights> rename_rig_weight_parts(const RigBindingWeights& weights,
                                                                               const std::vector<Uuid>& parts);

// A Mesh binding's captured rest coverage of one bound part, in the binding's space:
// 1 where the artwork covers, at a power-of-two cell fine enough for the mesh.
struct RigCagePart final {
  Uuid part;
  PaintFieldGrid coverage;
  friend bool operator==(const RigCagePart&, const RigCagePart&) = default;
};

struct RigBindingCage final {
  std::vector<RigCagePart> parts;
  std::uint64_t fingerprint{};  // derived from the parts by make_rig_binding_cage
  [[nodiscard]] const RigCagePart* part(const Uuid& id) const noexcept;
  friend bool operator==(const RigBindingCage& a, const RigBindingCage& b) { return a.parts == b.parts; }
};

// Finishes the fingerprint.
[[nodiscard]] std::shared_ptr<const RigBindingCage> make_rig_binding_cage(std::vector<RigCagePart> parts);
// Parts are unique.
[[nodiscard]] bool valid_rig_binding_cage(const RigBindingCage& cage) noexcept;

// Parts are unique and each has one grid per Bone.
[[nodiscard]] bool valid_rig_binding_weights(const RigBindingWeights& weights, std::size_t bones) noexcept;

// Weights of every Bone at a rest point, totalling at most 1; false (and all
// zero) where they total zero.
bool sample_rig_part_weights(const RigBindingWeights& weights, const RigPartWeights& part, Point rest,
                             std::span<double> out) noexcept;
// The part's Delta Mush mask at a rest point, 0..1.
[[nodiscard]] double sample_rig_mush_mask(const RigPartWeights& part, Point rest) noexcept;
}  // namespace vecto::core
