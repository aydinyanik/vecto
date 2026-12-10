// GAME-031: the events chunk of a Game Character. Vecto stores events per Action with their own
// payload; the format has one definition per name with default payload values and per-key
// overrides (runtime/spec/format.md 6.7 and 6.8 table 3).
#include "vecto/application/game_character_export.hpp"

#include <algorithm>

namespace vecto::application {

GameCharacterEventTable game_character_event_table(const std::vector<GameCharacterAction>& actions) {
  GameCharacterEventTable table;
  table.keys.resize(actions.size());
  for (std::size_t action = 0; action < actions.size(); ++action) {
    for (const auto& key : actions[action].events) {
      const auto found = std::ranges::find(table.definitions, key.name, &GameCharacterEventDefinition::name);
      if (found != table.definitions.end()) {
        table.keys[action].push_back(static_cast<std::size_t>(found - table.definitions.begin()));
        continue;
      }
      table.keys[action].push_back(table.definitions.size());
      table.definitions.push_back({key.id, key.name, key.integer, key.number, key.text});
    }
  }
  return table;
}

}  // namespace vecto::application
