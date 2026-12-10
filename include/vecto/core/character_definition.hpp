#pragma once
// Character Definitions (docs/plans/animation-layers-and-clips.md section 10.1): the
// optional, user-built description of a character that retargeting reads. Rig setup,
// never animated. One per character root object, stored with it in the document.
#include "vecto/core/document_value_types.hpp"
#include "vecto/core/game_character_intent.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vecto::core {
class Document;

inline constexpr std::size_t kMaximumCharacterChains = 256;
inline constexpr std::size_t kMaximumCharacterChainParts = 64;
inline constexpr std::size_t kMaximumCharacterNameBytes = 128;
inline constexpr std::size_t kMaximumCharacterPoseValues = 20000;

// A user-named, ordered run of parts from start to end ("Left Leg": thigh, shin,
// foot). Each part is a descendant of the one before it; a part belongs to at most
// one chain of the definition.
struct CharacterChain final {
  Uuid id;
  std::string name;
  std::vector<Uuid> parts;
  bool contact{};  // the chain's end touches the ground (feet; a quadruped's hands)
  friend bool operator==(const CharacterChain&, const CharacterChain&) = default;
};

// One value of the retarget pose: a part's Transform position, rotation or scale, or a
// Bone's Stretch (character_pose_properties).
struct CharacterPoseValue final {
  Uuid part;
  std::string property;
  double value{};
  friend bool operator==(const CharacterPoseValue&, const CharacterPoseValue&) = default;
};

// How retargeting compares the sizes of two characters.
enum class CharacterSizeMeasure : std::uint8_t {
  rest_height,  // the character's height at rest
  chain,        // the rest length of `size_chain`
};

struct CharacterDefinition final {
  Uuid owner;      // the character's root object
  Uuid root_part;  // the part whose motion moves the whole character; empty: the owner
  CharacterSizeMeasure size{CharacterSizeMeasure::rest_height};
  Uuid size_chain;  // with CharacterSizeMeasure::chain
  std::vector<CharacterChain> chains;
  // The retarget pose: the pose that lines characters up for transfer (arms down, legs
  // straight). Only the values that differ from rest; empty is the rest pose.
  std::vector<CharacterPoseValue> retarget_pose;
  // GAME-045 (decision D10): a defined character is the Game Character; these are its Game
  // Export settings (Attributes › Character › Game Export). Delivery configuration, never keyed (D5).
  GameCharacterIntent game_export;
  friend bool operator==(const CharacterDefinition&, const CharacterDefinition&) = default;
};

[[nodiscard]] std::string_view character_size_measure_name(CharacterSizeMeasure) noexcept;
[[nodiscard]] std::optional<CharacterSizeMeasure> parse_character_size_measure(std::string_view) noexcept;

// The objects a definition may name: the owner's descendants, in hierarchy order.
[[nodiscard]] std::vector<Uuid> character_parts_scope(const Document&, const Uuid& owner);
// Why a definition is invalid in `document`; empty when it is valid.
[[nodiscard]] std::string character_definition_problem(const Document&, const CharacterDefinition&);

// The retarget pose's properties of `part`: Transform position, rotation and scale, and a
// Bone's Stretch.
[[nodiscard]] std::vector<std::string_view> character_pose_properties(const Document&, const Uuid& part);
// A property's rest value: a Bone's captured rest position and rotation (Stretch 1), and
// otherwise the authored base value. None for a property the part does not have.
[[nodiscard]] std::optional<double> character_rest_value(const Document&, const Uuid& part, std::string_view property);
// The pose `shown` (a sampled snapshot of `document`) holds, as the values of the
// character's parts that differ from rest in `document`.
[[nodiscard]] std::vector<CharacterPoseValue> character_pose_from(const Document& document, const Document& shown,
                                                                  const Uuid& owner);
// Every retarget pose value of the character's parts: the stored value, else rest.
[[nodiscard]] std::vector<CharacterPoseValue> character_retarget_values(const Document&, const CharacterDefinition&);

// Measurements, read from the rig as it is authored (never stored).
// A part's length: a Bone's rest length; otherwise the distance to the next part's pivot.
[[nodiscard]] double character_part_length(const Document&, const CharacterChain&, std::size_t part);
[[nodiscard]] double character_chain_length(const Document&, const CharacterChain&);
// The height of the character's pivots and Bone tips (every object inside it), highest to lowest.
[[nodiscard]] double character_rest_height(const Document&, const CharacterDefinition&);
// The size measure's value; 0 when it cannot be measured.
[[nodiscard]] double character_size(const Document&, const CharacterDefinition&);

// Borrows its Document, reached as `document.characters`. Every edit replaces one
// whole definition; commands validate before setting.
class CharacterFamily final {
 public:
  explicit CharacterFamily(Document& document) noexcept : document_(document) {}
  CharacterFamily(const CharacterFamily&) = delete;
  CharacterFamily& operator=(const CharacterFamily&) = delete;
  [[nodiscard]] const std::vector<CharacterDefinition>& all() const noexcept;
  [[nodiscard]] const CharacterDefinition* find(const Uuid& owner) const noexcept;
  // The definition whose owner is `node` or an ancestor of it (the nearest one).
  [[nodiscard]] const CharacterDefinition* containing(const Uuid& node) const noexcept;
  // Adds or replaces the owner's definition; false (unchanged) when it is invalid.
  [[nodiscard]] bool set(CharacterDefinition);
  // Decoding: keeps a definition that a later hierarchy edit made invalid (Attributes
  // reports its problem) so saving never loses it. False for a defined or missing owner,
  // or a part naming a missing object.
  [[nodiscard]] bool restore(CharacterDefinition);
  bool remove(const Uuid& owner);
  // GAME-032: Active Skin's value (a Skin id of the definition, or empty for None) without
  // revalidating the definition; what sampling and the keyable property write. An id that
  // names no Skin (a key of a deleted Skin) sets None. False when the owner is not defined.
  bool set_active_skin(const Uuid& owner, const Uuid& skin);
  // Deletion cleanup: drops definitions of erased owners and erased parts.
  void erase_references(const std::function<bool(const Uuid&)>& erased);

 private:
  Document& document_;
};

}  // namespace vecto::core
