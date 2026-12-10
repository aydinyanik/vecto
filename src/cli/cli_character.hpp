#pragma once
// GAME-043: `vecto-cli export-character` (docs/features/headless-export.md, "Game Characters").
// Planning is metadata only: it selects the document's Game Characters, plans each one with the
// application's Game Character plan (the report rows that need no rendering) and resolves the
// files each export writes. The export itself runs the same application path as the desktop
// window and the bridge job (capture, atlas, writer, conformance check, publication).
#include "cli_options.hpp"
#include "vecto/application/game_character_export.hpp"

#include <filesystem>
#include <optional>
#include <set>
#include <stop_token>
#include <string>
#include <vector>

namespace vecto::core {
class Document;
}
namespace vecto::cli {

// Exit status of export-character beyond the shared 0, 2, 3 and 130: Refused rows blocked at
// least one selected character (the others are still exported).
inline constexpr int kExitRefused = 4;

struct CharacterTarget final {
  core::Uuid root;
  std::string group_name;
  application::GameCharacterPlan plan;  // document-only rows; the export adds rendering rows
  application::GameCharacterDestinations destinations;
  std::vector<std::filesystem::path> replace;  // existing files --overwrite replaces
  std::set<std::string> excluded;  // D12: --exclude, as row ids (the bridge's `exclude`)
};

struct CharacterPlan final {
  std::filesystem::path document, folder;
  bool dry_run{};
  bool check{};  // D12: --check renders and runs the runtime check, writes no character files
  std::vector<CharacterTarget> targets;  // document order
};

// The result of one character, as the JSON result and the report list it. D12: `checked`, a
// --check run whose runtime check passed.
enum class CharacterState { exportable, blocked, exported, checked, failed, cancelled };
struct CharacterResult final {
  CharacterState state{CharacterState::blocked};
  application::GameCharacterPlan plan;  // with the rendering rows after an export
  std::vector<std::filesystem::path> files;  // written files
  std::optional<application::GameCharacterConformance> conformance;
  std::string message;  // failure text
};

// Metadata-only: selection, report rows, destinations and existing-file checks. Throws
// std::invalid_argument / std::runtime_error (exit status 2) with a plain sentence.
[[nodiscard]] CharacterPlan plan_characters(const core::Document&, const Options&,
                                            const std::filesystem::path& working_directory =
                                                std::filesystem::current_path());

// 0, kExitRefused, 3 or 130 from the per-character results.
[[nodiscard]] int character_exit_code(std::span<const CharacterResult>, bool cancelled) noexcept;
// One JSON object: document, folder, dry run, exit code and one entry per character.
[[nodiscard]] std::string character_result_json(const CharacterPlan&, std::span<const CharacterResult>,
                                                int exit_code);
// Prints the results (text or JSON) and saves the --report file; returns the final exit code.
[[nodiscard]] int finish_characters(const CharacterPlan&, std::span<const CharacterResult>, const Options&,
                                    int exit_code);
// --dry-run: the preflight results of the plan.
[[nodiscard]] std::vector<CharacterResult> preflight_characters(const CharacterPlan&);

// Renders and publishes every exportable character (cli_character_export.cpp, vecto-cli only).
[[nodiscard]] int export_characters(core::Document, const CharacterPlan&, const Options&, std::stop_token);

}  // namespace vecto::cli
