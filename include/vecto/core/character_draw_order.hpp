#pragma once
// GAME-035: Draw Order of the parts of a defined character (docs/features/game-character-export.md
// "Draw Order", runtime/spec/format.md section 24). Every object inside a defined character
// carries a whole number, `node.draw_order` (Attributes > General, keyable, Step). The parts of
// the character are counted back to front in Object Manager order; an object with a Draw Order
// moves its block (the parts at or inside it) that many parts toward the front (positive) or the
// back (negative). Vecto's canvas (src/evaluation/character_draw_order_items.cpp) and the game
// runtime apply the same rule (part_draw_order in runtime/solver).
#include "vecto/core/document_value_types.hpp"

#include <cstdint>
#include <vector>

namespace vecto::core {
class Document;
struct CharacterDefinition;

inline constexpr std::int32_t kDrawOrderMinimum = -99;
inline constexpr std::int32_t kDrawOrderMaximum = 99;

// A Group or Bone the Draw Order walks through: its children are parts or further Groups.
[[nodiscard]] bool draw_order_container(const Document&, const Uuid&) noexcept;
// An object the Draw Order counts as one part: everything a Group or Bone holds that draws,
// such as a path, a cutout, a Drawing Layer or a Group drawn as one image (a Layout, a Pattern).
[[nodiscard]] bool draw_order_part(const Document&, const Uuid&) noexcept;
// The defined character whose Draw Order `object` takes part in: the outermost definition
// above it, when every object between that root and `object` is a container and `object` is
// a container or a part. Null for the root itself, objects outside characters and objects
// inside a part (inside a Drawing Layer, for example).
[[nodiscard]] const CharacterDefinition* draw_order_character(const Document&, const Uuid& object);

struct CharacterDrawOrderMove final {
  Uuid object;
  std::uint32_t first{};  // its block: parts [first, first + count)
  std::uint32_t count{};
  std::int32_t offset{};
};
// The parts of the character `root` back to front and the objects with a non-zero Draw Order
// whose block holds a part, outer objects first, back to front.
struct CharacterDrawOrder final {
  std::vector<Uuid> parts;
  std::vector<CharacterDrawOrderMove> moves;
};
[[nodiscard]] CharacterDrawOrder character_draw_order(const Document&, const Uuid& root);
// The order the parts of `plan` draw in: the rest index of the part drawn at each place,
// back to front.
[[nodiscard]] std::vector<std::uint32_t> character_part_order(const CharacterDrawOrder& plan);

}  // namespace vecto::core
