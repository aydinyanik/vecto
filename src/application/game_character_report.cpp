// GAME-004: the Game Character export report (export-classification.md "Rules for the
// report"): one status per contribution; an included Refused row blocks export.
#include "vecto/application/game_character_export.hpp"

#include <algorithm>

namespace vecto::application {

std::string_view game_character_status_name(GameCharacterStatus status) noexcept {
  switch (status) {
    case GameCharacterStatus::live: return "live";
    case GameCharacterStatus::converted: return "converted";
    case GameCharacterStatus::baked: return "baked";
    case GameCharacterStatus::refused: return "refused";
    case GameCharacterStatus::not_in_output: return "not_in_output";
  }
  return "not_in_output";
}

bool GameCharacterPlan::exportable() const noexcept {
  return !nodes.empty() && std::ranges::none_of(rows, [](const GameCharacterRow& row) {
    return row.status == GameCharacterStatus::refused && !row.excluded;
  });
}

std::size_t GameCharacterPlan::count(GameCharacterStatus status) const noexcept {
  // Rows left out of the export are not counted.
  return static_cast<std::size_t>(std::ranges::count_if(rows, [status](const GameCharacterRow& row) {
    return !row.excluded && row.status == status;
  }));
}

std::string game_character_report(const GameCharacterPlan& plan) {
  std::string text = "Game Character " + plan.name + ": " + std::to_string(plan.nodes.size()) + " nodes, " +
      std::to_string(plan.parts.size()) + " cutouts, " + std::to_string(plan.actions.size()) + " actions\n";
  for (const auto& row : plan.rows) {
    text += std::string(game_character_status_name(row.status)) + (row.excluded ? " (excluded)" : "") + "  " +
        row.feature + "  " + row.name;
    if (!row.reason.empty()) text += "  " + row.reason;
    text += '\n';
  }
  return text;
}

}  // namespace vecto::application
