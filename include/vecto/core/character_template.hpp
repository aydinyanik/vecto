#pragma once
// Character templates (docs/plans/animation-layers-and-clips.md section 10.1, "Templates";
// 10.6 item 2): a Character Definition's chain names, order and structure hints without
// object IDs, used as the starting suggestion on the next character. User-made, saved in
// the document; Export to Asset Library carries one to other documents. Rig setup, never
// animated.
#include "vecto/core/character_suggest.hpp"
#include "vecto/core/rig_name_words.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
class Document;

inline constexpr std::size_t kMaximumCharacterTemplates = 256;

// Where a chain lies against the character's root in the rig as it is authored.
enum class CharacterPlacement : std::uint8_t { level, above, below };
[[nodiscard]] std::string_view character_placement_name(CharacterPlacement) noexcept;
[[nodiscard]] std::optional<CharacterPlacement> parse_character_placement(std::string_view) noexcept;

// A chain as a template keeps it: its name and Contact, and hints that find the matching
// run of parts on another rig.
struct CharacterTemplateChain final {
  std::string name;
  bool contact{};
  // One per part: the synonym group's word ("thigh") when the part's name has a meaning,
  // otherwise its normalised words ("upper wing"); empty for a part whose name says nothing.
  std::vector<std::string> part_words;
  RigSide side{RigSide::none};
  std::string qualifier;  // "front", "hind"…; empty when the chain has none
  CharacterPlacement placement{CharacterPlacement::level};
  friend bool operator==(const CharacterTemplateChain&, const CharacterTemplateChain&) = default;
};

struct CharacterTemplate final {
  Uuid id;
  std::string name;
  std::vector<CharacterTemplateChain> chains;
  CharacterSizeMeasure size{CharacterSizeMeasure::rest_height};
  std::size_t size_chain{};  // index into `chains` with CharacterSizeMeasure::chain
  friend bool operator==(const CharacterTemplate&, const CharacterTemplate&) = default;
};

// Why a template is invalid; empty when it is valid (names, limits, size chain index).
[[nodiscard]] std::string character_template_problem(const CharacterTemplate&);

// The template of `definition` as `document` holds its rig, named `name`, with a new ID.
[[nodiscard]] CharacterTemplate character_template_from(const Document&, const CharacterDefinition&,
                                                        std::string name, const RigSynonyms&);

// A starting definition for `owner` from `pattern`: Suggest Chains finds the runs of parts,
// and each template chain takes the run that matches it best (side, qualifier, part
// meanings, part count, placement), each run at most once. The chains keep the template's
// names, order and Contact; a template chain without a matching run stays empty, to be
// filled with Pick. Runs no template chain claims are left out. Sources: one per chain.
[[nodiscard]] CharacterSuggestion character_template_suggestion(const Document&, const Uuid& owner,
                                                                const CharacterTemplate& pattern,
                                                                const RigSynonyms&);

// Borrows its Document, reached as `document.character_templates`. Template names are
// unique without case.
class CharacterTemplateFamily final {
 public:
  explicit CharacterTemplateFamily(Document& document) noexcept : document_(document) {}
  CharacterTemplateFamily(const CharacterTemplateFamily&) = delete;
  CharacterTemplateFamily& operator=(const CharacterTemplateFamily&) = delete;
  [[nodiscard]] const std::vector<CharacterTemplate>& all() const noexcept;
  [[nodiscard]] const CharacterTemplate* find(const Uuid& id) const noexcept;
  [[nodiscard]] const CharacterTemplate* find_named(std::string_view name) const noexcept;
  // `base`, or `base 2`, `base 3`… when another template has that name.
  [[nodiscard]] std::string unique_name(std::string_view base) const;
  // Adds or replaces the template with its ID; false (unchanged) when it is invalid or its
  // name is another template's.
  [[nodiscard]] bool set(CharacterTemplate);
  // Decoding: set() without the change mark.
  [[nodiscard]] bool restore(CharacterTemplate);
  bool remove(const Uuid& id);

 private:
  Document& document_;
};

}  // namespace vecto::core
