#pragma once
// GAME-021: a Game Character's Spring, Delay and Spring Chain tags compiled into the runtime's
// stateful constraint entries (runtime/spec/format.md section 14.6). The constraint compiler
// (game_character_constraints.cpp) calls it for each enabled tag of these kinds, in the
// program's order; anything the game cannot step the way Vecto does is Refused with a reason.
#include "vecto/application/game_character_constraints.hpp"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>

namespace vecto::core {
struct ConstraintTag;
}

namespace vecto::application {

// Fills `entry` for `tag`, owned by plan node `owner_node`. Returns the reason the tag is
// Refused, or an empty text. `node_of` gives a document object's plan node.
[[nodiscard]] std::string compile_game_character_secondary_motion(
    const core::Document& document, const core::ConstraintTag& tag, const core::Uuid& owner, std::size_t owner_node,
    const std::function<std::optional<std::size_t>(const core::Uuid&)>& node_of, const GameCharacterPlan& plan,
    GameCharacterConstraint& entry);

}  // namespace vecto::application
