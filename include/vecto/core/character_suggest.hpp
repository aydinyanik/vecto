#pragma once
// Suggest Chains (docs/plans/animation-layers-and-clips.md section 10.1): a starting
// Character Definition read from the rig. IK Chain tags, then unbranched runs of the
// hierarchy, split where part names change meaning; sides from names, symmetry pairs
// and mirrored placement; labels from names, else from placement (legs reach the
// ground, a run from the root to a branch is the spine). Every suggestion is shown to
// the user and only counts once accepted.
#include "vecto/core/character_definition.hpp"
#include "vecto/core/rig_name_words.hpp"

#include <string>
#include <vector>

namespace vecto::core {

// Where a suggested chain came from.
enum class CharacterChainSource : std::uint8_t { ik_chain, names, structure, placement };
[[nodiscard]] std::string_view character_chain_source_name(CharacterChainSource) noexcept;

struct CharacterSuggestion final {
  CharacterDefinition definition;  // new chain IDs
  std::vector<CharacterChainSource> sources;  // one per chain
};

// The parts Suggest Chains considers: the character's Bones when it has any, otherwise
// its Groups (Drawing Layers included) that hold something.
[[nodiscard]] std::vector<Uuid> character_candidate_parts(const Document&, const Uuid& owner);

[[nodiscard]] CharacterSuggestion suggest_character(const Document&, const Uuid& owner, const RigSynonyms&);

}  // namespace vecto::core
