// GAME-043: the export step of `vecto-cli export-character`. It runs the application's Game
// Character export exactly as the desktop window and the bridge job do: capture on the editor
// thread, then export_game_character (rest-pose atlas through the production Final renderer,
// JSON, binary, conformance check) and publish_game_character on one worker thread.
#include "cli_character.hpp"

#include "../ui/desktop/output_resources.hpp"
#include "../ui/windows/lottie_rasterizer.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/editor.hpp"

#include <algorithm>
#include <exception>
#include <stdexcept>
#include <thread>

namespace vecto::cli {

int export_characters(core::Document document, const CharacterPlan& plan, const Options& options,
                      std::stop_token stop) {
  std::vector<CharacterResult> results = preflight_characters(plan);
  // The artboards holding an exportable character; blocked characters are never captured.
  std::vector<core::Uuid> artboards;
  for (const auto& target : plan.targets) {
    if (!target.plan.exportable()) continue;
    // GAME-044: the boards of Shared Atlas partners too; they export with the character.
    std::vector<core::Uuid> roots{target.root};
    roots.insert(roots.end(), target.plan.partners.begin(), target.plan.partners.end());
    for (const auto& root : roots) {
      const auto* board = document.owning_artboard(root);
      if (board && std::ranges::find(artboards, board->id) == artboards.end()) artboards.push_back(board->id);
    }
  }
  // GAME-044: a selected character that is a Shared Atlas partner of an earlier selected one is
  // exported by that one's export (once), not again.
  std::vector<std::size_t> exported_with(plan.targets.size(), plan.targets.size());
  for (std::size_t i = 0; i < plan.targets.size(); ++i) {
    if (exported_with[i] != plan.targets.size()) continue;
    for (std::size_t j = i + 1; j < plan.targets.size(); ++j)
      if (std::ranges::find(plan.targets[i].plan.partners, plan.targets[j].root) != plan.targets[i].plan.partners.end())
        exported_with[j] = i;
  }
  bool cancelled{};
  try {
    if (!artboards.empty()) {
      auto editor = ui::desktop::prepare_output_editor(std::move(document), artboards, stop);
      // Editor thread: capture every exportable character first.
      std::vector<std::optional<application::GameCharacterSnapshot>> snapshots(plan.targets.size());
      for (std::size_t i = 0; i < plan.targets.size(); ++i) {
        if (results[i].state != CharacterState::exportable) continue;
        if (exported_with[i] != plan.targets.size()) continue;  // GAME-044
        if (stop.stop_requested()) throw std::runtime_error("Export cancelled");
        try {
          auto snapshot = application::capture_game_character(*editor, plan.targets[i].root);
          ui::desktop::complete_output_fonts(snapshot.rest, stop);
          snapshot.rasterizer = ui::windows::lottie_rasterizer();
          snapshot.excluded = plan.targets[i].excluded;  // D12: --exclude
          snapshots[i] = std::move(snapshot);
        } catch (const std::exception& error) {
          if (stop.stop_requested()) throw;
          results[i].state = CharacterState::failed;
          results[i].message = error.what();
        }
      }
      // Worker thread: the renderer the rasterizer creates lives and ends on it.
      std::jthread worker([&] {
        for (std::size_t i = 0; i < plan.targets.size(); ++i) {
          if (!snapshots[i]) continue;
          auto& result = results[i];
          const auto& target = plan.targets[i];
          try {
            auto exported = application::export_game_character(std::move(*snapshots[i]), stop);
            snapshots[i].reset();
            if (stop.stop_requested()) throw std::runtime_error("Export cancelled");
            result.plan = std::move(exported.plan);
            result.conformance = std::move(exported.conformance);
            if (!exported.files) {
              // A rendering-time row (empty cutout, atlas size, ...) is Refused.
              result.state = CharacterState::blocked;
              continue;
            }
            // GAME-044: every written file, every atlas page of every Size included. D12: --check
            // writes nothing; a passed runtime check is `checked`.
            const auto done = plan.check ? CharacterState::checked : CharacterState::exported;
            if (!plan.check)
              result.files = application::publish_game_character(*exported.files, target.destinations, target.replace, stop);
            result.state = done;
            // GAME-044: selected Shared Atlas partners report their own files and runtime check.
            for (auto& partner : exported.partners) {
              for (std::size_t j = 0; j < plan.targets.size(); ++j) {
                if (exported_with[j] != i || plan.targets[j].root != partner.plan.root) continue;
                auto& grouped = results[j];
                grouped.plan = std::move(partner.plan);
                grouped.conformance = std::move(partner.conformance);
                for (const auto& file : result.files)
                  if (file.filename().string().starts_with(grouped.plan.name + ".vchar")) grouped.files.push_back(file);
                grouped.state = grouped.conformance && grouped.conformance->passed ? done : CharacterState::failed;
              }
            }
            if (!result.conformance || !result.conformance->passed) {
              // The files are written, as the desktop does; a script must still see the failure.
              result.state = CharacterState::failed;
              result.message = result.conformance ? application::game_character_conformance_line(*result.conformance)
                                                  : "The runtime check did not run";
            }
          } catch (const std::exception& error) {
            result.state = stop.stop_requested() ? CharacterState::cancelled : CharacterState::failed;
            result.message = error.what();
          }
        }
      });
      worker.join();
      // GAME-044: a partner whose group did not export shares the group's outcome.
      for (std::size_t j = 0; j < plan.targets.size(); ++j) {
        const auto i = exported_with[j];
        if (i == plan.targets.size() || results[j].state != CharacterState::exportable) continue;
        const bool group_done = results[i].state == CharacterState::exported || results[i].state == CharacterState::checked;
        results[j].state = group_done ? CharacterState::failed : results[i].state;
        results[j].message = "Exports with " + plan.targets[i].group_name + " (Shared Atlas), which did not export.";
      }
    }
  } catch (const std::exception& error) {
    cancelled = stop.stop_requested();
    for (auto& result : results) {
      if (result.state != CharacterState::exportable) continue;
      result.state = cancelled ? CharacterState::cancelled : CharacterState::failed;
      result.message = error.what();
    }
  }
  // Exportable here means it was never reached (cancelled before its turn).
  for (auto& result : results)
    if (result.state == CharacterState::exportable) result.state = CharacterState::cancelled;
  cancelled = cancelled || stop.stop_requested();
  return finish_characters(plan, results, options, character_exit_code(results, cancelled));
}

}  // namespace vecto::cli
