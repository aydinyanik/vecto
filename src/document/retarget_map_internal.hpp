#pragma once
// Helpers shared by retarget_map.cpp and retarget_playback.cpp.
#include "vecto/core/character_definition.hpp"

#include <optional>
#include <string_view>
#include <vector>

namespace vecto::core::retarget_detail {

inline constexpr std::string_view kBoneStretch = "bone.stretch";

[[nodiscard]] const CharacterChain* chain_in(const CharacterDefinition&, const Uuid& id) noexcept;
// The part whose motion moves the whole character: the definition's root, else its owner.
[[nodiscard]] Uuid root_part(const CharacterDefinition&) noexcept;
// The character's root object and everything inside it.
[[nodiscard]] std::vector<Uuid> character_objects(const Document&, const Uuid& owner);

// One IK Chain tag on one of the character's objects.
struct CharacterIkChain final {
  Uuid owner;
  Uuid tag;
  std::vector<Uuid> bones;  // root first
  Uuid end_target;
  Uuid bend_target;
  bool enabled{true};
};
[[nodiscard]] std::vector<CharacterIkChain> character_ik_chains(const Document&, const std::vector<Uuid>& objects);

// Each part's length on the artboard in `document`'s pose: a Bone from its pivot to its tip,
// another part to the next part's pivot (the last one 0).
[[nodiscard]] std::vector<double> artboard_part_lengths(const Document&, const CharacterChain&);
// Where each part starts along the chain, as a fraction of its length, and 1 at the end
// (lengths.size() + 1 values). A chain without length spreads its parts evenly.
[[nodiscard]] std::vector<double> chain_fractions(const std::vector<double>& lengths);
// The stretch of `chain` (fractions of its length, from `starts`) that IK Chain `ik` covers;
// none when some of its bones are outside the chain or out of order.
struct ChainSpan final {
  double from{};
  double to{1.0};
};
[[nodiscard]] std::optional<ChainSpan> ik_span(const CharacterChain&, const std::vector<double>& starts,
                                               const CharacterIkChain& ik);
// The first enabled IK Chain among `chains` that lies within `chain`, as a span.
[[nodiscard]] std::optional<ChainSpan> own_ik_span(const CharacterChain&, const std::vector<double>& starts,
                                                   const std::vector<CharacterIkChain>& chains);
// Target chain length over source chain length, on the artboard at rest; 0 when either has none.
[[nodiscard]] double measured_chain_ratio(const Document&, const CharacterChain& source, const CharacterChain& target);

}  // namespace vecto::core::retarget_detail
