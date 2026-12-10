#pragma once

#include "vecto/core/document_value_types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace vecto::core {
struct DrawItem;
struct CloneOccurrence;

enum class OccurrenceExpansionKind : std::uint8_t { instance_reference, generated_slot };
struct OccurrenceExpansion final {
  OccurrenceExpansionKind kind{OccurrenceExpansionKind::instance_reference};
  Uuid owner, source_root;
  std::uint32_t index{}; // Stable generator occurrence index; zero for a reference.
  friend bool operator==(const OccurrenceExpansion&, const OccurrenceExpansion&) = default;
};
using OccurrenceExpansionPath = std::vector<OccurrenceExpansion>; // Outermost first.

// Lifetime identity of an evaluated occurrence, independent of paint order,
// geometry allocation, tessellation and placement.
struct SolidFrameOccurrence final {
  struct Clone final {
    Uuid owner, source;
    std::uint32_t instance{};
    friend bool operator==(const Clone&, const Clone&) = default;
  };
  Uuid solid_owner, owner, source, source_root;
  std::uint32_t instance{}, member{};
  std::vector<Clone> clones;
  OccurrenceExpansionPath expansion_path{};
  friend bool operator==(const SolidFrameOccurrence&, const SolidFrameOccurrence&) = default;
};

struct SolidFrameOccurrenceHash final {
  [[nodiscard]] std::size_t operator()(const SolidFrameOccurrence&) const noexcept;
};

[[nodiscard]] SolidFrameOccurrence make_frame_occurrence(Uuid solid_owner, const DrawItem&);
void prepend_occurrence_expansion(DrawItem&, const OccurrenceExpansion&);
[[nodiscard]] SolidFrameOccurrence make_frame_occurrence(
    Uuid solid_owner, Uuid owner, Uuid source, Uuid source_root,
    std::uint32_t instance, std::uint32_t member, bool generated,
    std::span<const CloneOccurrence> clones,
    std::span<const OccurrenceExpansion> expansion_path = {});
}  // namespace vecto::core
