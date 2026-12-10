#pragma once
// Rig name normalisation for Suggest Chains (docs/plans/animation-layers-and-clips.md
// section 10.1). Case is ignored; camelCase, digits and separators split words; side
// tokens become a side and trailing numbers an index. A synonym list maps the words
// rigs use for one part ("shin", "calf", "lower leg") to one meaning. The list is a
// per-user setting; it feeds suggestions only, never playback.
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {

enum class RigSide : std::uint8_t { none, left, right };

// One meaning: the canonical part word, the chain a run of such parts makes ("leg";
// "root" marks the part that moves the whole character), and the words rigs use for
// it, each compared without case, spaces or separators ("upper leg" = "UpperLeg").
struct RigSynonymGroup final {
  std::string word;
  std::string chain;
  std::vector<std::string> synonyms;
  friend bool operator==(const RigSynonymGroup&, const RigSynonymGroup&) = default;
};

// A word that sorts chains of one kind ("fore" and "front" give Front Leg).
struct RigQualifier final {
  std::string word;
  std::vector<std::string> synonyms;
  friend bool operator==(const RigQualifier&, const RigQualifier&) = default;
};

struct RigSynonyms final {
  std::vector<RigSynonymGroup> groups;
  std::vector<RigQualifier> qualifiers;
  std::vector<std::string> ignored;  // rig suffixes without meaning: jnt, ctrl, grp…
  friend bool operator==(const RigSynonyms&, const RigSynonyms&) = default;
};

inline constexpr std::size_t kMaximumRigSynonymGroups = 2000;
inline constexpr std::size_t kMaximumRigSynonymWords = 20000;

// The starter list: human rig conventions in common use, animals and vehicles.
[[nodiscard]] const RigSynonyms& starter_rig_synonyms();

struct RigNameWords final {
  std::vector<std::string> words;  // lower case, without side, index and ignored words
  RigSide side{RigSide::none};
  std::optional<int> index;
  std::string qualifier;  // from a quadruped corner token: "LF" is the left front
};
[[nodiscard]] RigNameWords rig_name_words(std::string_view name, const RigSynonyms&);

// What a name means: the synonym group its words match (the longest run of words
// wins), and a qualifier word when another word carries the meaning.
struct RigNameMeaning final {
  const RigSynonymGroup* group{};
  std::string qualifier;
  RigSide side{RigSide::none};
  std::optional<int> index;
};
[[nodiscard]] RigNameMeaning rig_name_meaning(std::string_view name, const RigSynonyms&);

// The list as JSON for export and import ({"format": "vecto.rig-synonyms", ...}).
[[nodiscard]] std::string encode_rig_synonyms(const RigSynonyms&);
[[nodiscard]] std::optional<RigSynonyms> decode_rig_synonyms(std::string_view json, std::string& error);

}  // namespace vecto::core
