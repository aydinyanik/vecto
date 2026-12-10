// GAME-043: planning, results and the report of `vecto-cli export-character`.
#include "cli_character.hpp"

#include "vecto/application/output.hpp"
#include "vecto/core/automation_commands.hpp"
#include "vecto/core/automation_output.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/group_intent.hpp"

#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QString>

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>

namespace vecto::cli {
namespace {

using application::GameCharacterStatus;

constexpr std::array kStatuses{GameCharacterStatus::live, GameCharacterStatus::converted, GameCharacterStatus::baked,
                               GameCharacterStatus::refused, GameCharacterStatus::not_in_output};

QString text(std::string_view value) {
  return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

QString path_text(const std::filesystem::path& value) {
  return text(path_utf8(value));
}

std::string_view state_name(CharacterState state) noexcept {
  switch (state) {
    case CharacterState::exportable: return "exportable";
    case CharacterState::blocked: return "blocked";
    case CharacterState::exported: return "exported";
    case CharacterState::checked: return "checked";  // D12
    case CharacterState::failed: return "failed";
    case CharacterState::cancelled: return "cancelled";
  }
  return "failed";
}

std::string lowercase(std::string value) {
  std::ranges::transform(value, value.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return value;
}

// The document's Game Characters (GAME-045: its defined characters) in document order.
std::vector<const core::GroupIntent*> game_characters(const core::Document& document) {
  std::vector<const core::GroupIntent*> result;
  for (const auto& group : document.groups())
    if (document.characters.find(group.id)) result.push_back(&group);
  return result;
}

// --character, --all or the only one; exact, case-sensitive names, IDs for ambiguous names.
std::vector<const core::GroupIntent*> select_characters(const core::Document& document, const Options& options) {
  const auto all = game_characters(document);
  if (all.empty())
    throw std::runtime_error("The document has no defined character; use Animation › Define Character in the "
                             "object's right-click menu");
  if (options.all_characters) return all;
  if (options.characters.empty()) {
    if (all.size() != 1)
      throw std::invalid_argument("The document has " + std::to_string(all.size()) +
                                  " defined characters; choose with --character or --all");
    return all;
  }
  std::vector<const core::GroupIntent*> selected;
  for (const auto& selector : options.characters) {
    std::vector<const core::GroupIntent*> matches;
    for (const auto* group : all)
      if (group->id.text() == selector || group->name == selector) matches.push_back(group);
    if (matches.empty()) throw std::invalid_argument("--character: no defined character named " + selector);
    if (matches.size() > 1)
      throw std::invalid_argument("--character: several defined characters are named " + selector + "; use the ID");
    if (std::ranges::find(selected, matches.front()) == selected.end()) selected.push_back(matches.front());
  }
  // Document order, like render's artboard selection.
  std::vector<const core::GroupIntent*> ordered;
  for (const auto* group : all)
    if (std::ranges::find(selected, group) != selected.end()) ordered.push_back(group);
  return ordered;
}

// D12: the row ids one --exclude selector leaves out of `plan`: every row whose id, object ID or
// exact name it is. A name must belong to one object (a Mesh binding with Deformation Both has
// two rows); empty when nothing in this character matches.
std::set<std::string> excluded_rows(const application::GameCharacterPlan& plan, const std::string& selector) {
  std::set<std::string> rows;
  std::set<std::string> objects;
  for (const auto& row : plan.rows) {
    if (row.id != selector && row.source.text() != selector && row.name != selector) continue;
    rows.insert(row.id);
    objects.insert(row.source.text());
  }
  if (objects.size() > 1)
    throw std::invalid_argument("--exclude: several report rows of " + plan.name + " are named " + selector +
                                "; use the row ID (--dry-run --json lists them)");
  return rows;
}

std::filesystem::path output_folder(const Options& options, const std::filesystem::path& working_directory) {
  std::filesystem::path folder;
  if (options.output_directory) {
    folder = options.output_directory->is_absolute() ? *options.output_directory
                                                      : working_directory / *options.output_directory;
  } else {
    const auto document = options.document.is_absolute() ? options.document : working_directory / options.document;
    folder = document.parent_path();
  }
  folder = folder.lexically_normal();
  std::error_code error;
  if (!std::filesystem::is_directory(folder, error))
    throw std::runtime_error("--output-dir: " + path_utf8(folder) + " is not an existing folder");
  return folder;
}

QJsonObject report_json(const application::GameCharacterPlan& plan) {
  QJsonObject counts;
  for (const auto status : kStatuses)
    counts[text(application::game_character_status_name(status))] = static_cast<double>(plan.count(status));
  QJsonArray rows;
  for (const auto& row : plan.rows) {
    rows.append(QJsonObject{{"id", text(row.id)},
                            {"object", text(row.source.text())},
                            {"name", text(row.name)},
                            {"feature", text(row.feature)},
                            {"status", text(application::game_character_status_name(row.status))},
                            {"reason", text(row.reason)},
                            {"excluded", row.excluded},
                            // GAME-013: a Corrections row's measured largest drift, null until fitted.
                            {"drift", row.drift ? QJsonValue(*row.drift) : QJsonValue(QJsonValue::Null)},
                            // GAME-040: where the drift is largest, as the bridge rows give it.
                            {"drift_action", row.drift_action.empty() ? QJsonValue(QJsonValue::Null)
                                                                      : QJsonValue(text(row.drift_action))},
                            {"drift_frame", row.drift_frame ? QJsonValue(*row.drift_frame) : QJsonValue(QJsonValue::Null)}});
  }
  const QJsonObject settings{{"output_name", text(plan.settings.output_name)},
                             {"atlas_scale", plan.settings.atlas_scale},
                             {"padding", static_cast<double>(plan.settings.padding)},
                             // GAME-013
                             {"deformation", text(core::game_character_deformation_name(plan.settings.deformation))},
                             {"tolerance", plan.settings.tolerance}};
  return {{"name", text(plan.name)},
          {"settings", settings},
          {"exportable", plan.exportable()},
          {"counts", counts},
          {"rows", rows},
          {"nodes", static_cast<double>(plan.nodes.size())},
          {"cutouts", static_cast<double>(plan.parts.size())},
          {"actions", static_cast<double>(plan.actions.size())}};
}

QJsonValue conformance_json(const std::optional<application::GameCharacterConformance>& result) {
  if (!result) return QJsonValue(QJsonValue::Null);
  return QJsonObject{{"passed", result->passed},
                     {"line", text(application::game_character_conformance_line(*result))},
                     {"largest", result->largest},
                     {"allowed", result->allowed},
                     {"action", result->action.empty() ? QJsonValue(QJsonValue::Null) : QJsonValue(text(result->action))},
                     {"frame", result->frame},
                     {"poses", static_cast<double>(result->poses)},
                     {"values", static_cast<double>(result->values)},
                     {"failures", static_cast<double>(result->failures)},
                     {"first_failure", text(result->first_failure)},
                     {"error", text(result->error)}};
}

void write_report(const std::filesystem::path& path, std::string_view json) {
  application::OutputPublication publication(std::filesystem::absolute(path), json.size() + 1);
  {
    std::ofstream stream(publication.file(), std::ios::binary | std::ios::trunc);
    stream.exceptions(std::ios::failbit | std::ios::badbit);
    stream.write(json.data(), static_cast<std::streamsize>(json.size()));
    stream.put('\n');
    stream.close();
  }
  publication.commit();
}

void print_text(const CharacterPlan& plan, std::span<const CharacterResult> results, int exit_code) {
  for (std::size_t i = 0; i < results.size(); ++i) {
    const auto& target = plan.targets[i];
    const auto& result = results[i];
    std::cout << target.group_name << " (" << result.plan.name << "): " << state_name(result.state) << '\n';
    // GAME-013: the saved Deformation and Tolerance, and each fitted row's drift.
    std::cout << "  Deformation: " << core::game_character_deformation_name(result.plan.settings.deformation)
              << ", tolerance " << result.plan.settings.tolerance << '\n';
    for (const auto& row : result.plan.rows)
      if (row.drift)
        std::cout << "  Drift: " << row.feature << ' ' << row.name << ": " << *row.drift << " px\n";
    for (const auto& row : result.plan.rows)
      if (row.status == GameCharacterStatus::refused && !row.excluded)
        std::cout << "  Refused: " << row.feature << ' ' << row.name << ": " << row.reason << '\n';
    if (plan.dry_run)
      for (const auto& file : target.destinations.files())
        std::cout << "  Would write: " << path_utf8(file) << '\n';
    for (const auto& file : result.files) std::cout << "  Written: " << path_utf8(file) << '\n';
    if (result.conformance) std::cout << "  " << application::game_character_conformance_line(*result.conformance) << '\n';
  }
  std::cout << (exit_code == 0 ? "Completed" : exit_code == kExitRefused ? "Blocked" : exit_code == 130 ? "Cancelled" : "Failed")
            << '\n';
}

}  // namespace

CharacterPlan plan_characters(const core::Document& document, const Options& options,
                              const std::filesystem::path& working_directory) {
  CharacterPlan result;
  result.document = options.document;
  result.dry_run = options.dry_run;
  result.check = options.check;  // D12
  result.folder = output_folder(options, working_directory);
  std::vector<std::pair<std::string, std::string>> names;  // lowercase output name, Group name
  std::set<std::string> matched;  // D12: --exclude selectors that matched a row
  for (const auto* group : select_characters(document, options)) {
    CharacterTarget target;
    target.root = group->id;
    target.group_name = group->name;
    target.plan = application::plan_game_character(document, group->id);
    // D12: --exclude, resolved on the full rows, then the plan without them (as the bridge's `exclude`).
    for (const auto& selector : options.exclude) {
      const auto rows = excluded_rows(target.plan, selector);
      if (!rows.empty()) matched.insert(selector);
      target.excluded.insert(rows.begin(), rows.end());
    }
    if (!target.excluded.empty()) target.plan = application::plan_game_character(document, group->id, target.excluded);
    // The files of two characters must differ, also where file names ignore case.
    const auto key = lowercase(target.plan.name);
    if (const auto same = std::ranges::find(names, key, &std::pair<std::string, std::string>::first);
        same != names.end())
      throw std::runtime_error("Game Characters " + same->second + " and " + group->name + " both write " +
                               target.plan.name + "; give one a different Output Name");
    names.emplace_back(key, group->name);
    if (options.check) {  // D12: a check writes no character files
      result.targets.push_back(std::move(target));
      continue;
    }
    const application::GameCharacterOutputs outputs{options.character_json, options.character_binary};  // D12
    target.destinations = application::game_character_destinations(target.plan, result.folder, outputs);
    for (const auto& file : target.destinations.files()) {
      bool existing{};
      if (const auto refused = core::validate_output_destination(file, options.overwrite, &existing)) {
        if (refused->code == "file_exists")
          throw std::runtime_error(path_utf8(file) + " already exists; use --overwrite to replace it");
        throw std::runtime_error(path_utf8(file) + ": " + refused->message);
      }
      if (existing) target.replace.push_back(file);
    }
    result.targets.push_back(std::move(target));
  }
  for (const auto& selector : options.exclude)
    if (!matched.contains(selector))
      throw std::invalid_argument("--exclude: no report row of the selected characters is named " + selector);
  return result;
}

std::vector<CharacterResult> preflight_characters(const CharacterPlan& plan) {
  std::vector<CharacterResult> results;
  for (const auto& target : plan.targets) {
    CharacterResult result;
    result.plan = target.plan;
    result.state = target.plan.exportable() ? CharacterState::exportable : CharacterState::blocked;
    results.push_back(std::move(result));
  }
  return results;
}

int character_exit_code(std::span<const CharacterResult> results, bool cancelled) noexcept {
  if (cancelled) return 130;
  int code = 0;
  for (const auto& result : results) {
    if (result.state == CharacterState::cancelled) return 130;
    if (result.state == CharacterState::failed) code = 3;
    else if (result.state == CharacterState::blocked && code == 0) code = kExitRefused;
  }
  return code;
}

std::string character_result_json(const CharacterPlan& plan, std::span<const CharacterResult> results,
                                   int exit_code) {
  QJsonArray characters;
  for (std::size_t i = 0; i < results.size(); ++i) {
    const auto& target = plan.targets[i];
    const auto& result = results[i];
    QJsonArray destinations;
    for (const auto& file : target.destinations.files()) destinations.append(path_text(file));
    QJsonArray files;
    for (const auto& file : result.files) files.append(path_text(file));
    characters.append(QJsonObject{{"id", text(target.root.text())},
                                  {"name", text(target.group_name)},
                                  {"state", text(state_name(result.state))},
                                  {"report", report_json(result.plan)},
                                  {"destinations", destinations},
                                  {"replaces", static_cast<double>(target.replace.size())},
                                  {"files", files},
                                  {"conformance", conformance_json(result.conformance)},
                                  {"message", text(result.message)}});
  }
  const QJsonObject root{{"command", "export-character"},
                         {"document", path_text(plan.document)},
                         {"folder", path_text(plan.folder)},
                         {"dry_run", plan.dry_run},
                         {"check", plan.check},  // D12
                         {"exit_code", exit_code},
                         {"characters", characters}};
  return QJsonDocument(root).toJson(QJsonDocument::Compact).toStdString();
}

int finish_characters(const CharacterPlan& plan, std::span<const CharacterResult> results, const Options& options,
                      int exit_code) {
  for (std::size_t i = 0; i < results.size(); ++i)
    if (!results[i].message.empty())
      std::cerr << "vecto-cli: " << plan.targets[i].group_name << ": " << results[i].message << '\n';
  if (options.report) {
    try {
      write_report(*options.report, character_result_json(plan, results, exit_code));
    } catch (const std::exception& error) {
      std::cerr << "vecto-cli: Report publication failed: " << error.what() << '\n';
      if (exit_code != 130) exit_code = 3;
    }
  }
  if (options.json) std::cout << character_result_json(plan, results, exit_code) << '\n' << std::flush;
  else print_text(plan, results, exit_code);
  return exit_code;
}

}  // namespace vecto::cli
