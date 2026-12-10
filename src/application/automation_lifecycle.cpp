#include "vecto/core/automation_commands.hpp"
#include "vecto/core/editor_core.hpp"

#include <system_error>

namespace vecto::core {
namespace {
std::optional<LifecycleRefusal> refuse(std::string code, std::string message) {
  return LifecycleRefusal{std::move(code), std::move(message)};
}
}  // namespace

std::optional<LifecycleRefusal> AutomationCommands::lifecycle_precondition(const AutomationState& expected) const {
  if (!editor_.session_.document_open) return refuse("document_closed", "No document is open");
  if (busy()) return refuse("busy", "Finish the active edit, audition or transaction first");
  const auto current = state();
  if (current.document != expected.document || current.session != expected.session ||
      current.restoration != expected.restoration || current.revision != expected.revision ||
      current.history != expected.history)
    return refuse("stale_context", "The document, its restoration lineage or its history changed");
  return std::nullopt;
}

std::optional<LifecycleRefusal> AutomationCommands::unsaved_precondition(bool dirty, bool has_path,
                                                                         UnsavedChoice choice) {
  if (!dirty || choice == UnsavedChoice::discard) return std::nullopt;
  if (choice == UnsavedChoice::refuse)
    return refuse("unsaved_changes", "The document has unsaved edits; choose save or discard explicitly");
  if (!has_path) return refuse("path_required", "Save the untitled document with Save As before replacing it");
  return std::nullopt;
}

std::optional<LifecycleRefusal> AutomationCommands::validate_document_path(
    const std::filesystem::path& path, DocumentPathUse use, bool overwrite) {
  const auto bytes = path.u8string();
  if (bytes.empty() || !path.is_absolute() || path != path.lexically_normal() || !path.has_filename())
    return refuse("invalid_path", "Use an absolute, normalized file path");
  if (bytes.size() > kDocumentPathBytes) return refuse("limit_exceeded", "Document paths are limited to 4096 bytes");
  const bool folder = use == DocumentPathUse::save_as_folder;
  if (path.extension() != (folder ? ".vectoproject" : ".vecto"))
    return refuse("unsupported_format", folder ? "Project folders end in .vectoproject"
                                               : "Document lifecycle uses .vecto files");
  std::error_code error;
  const auto status = std::filesystem::status(path, error);
  const bool exists = std::filesystem::exists(status);
  if (folder) {
    if (!std::filesystem::is_directory(path.parent_path(), error))
      return refuse("invalid_path", "The destination folder does not exist");
    return exists ? refuse("file_exists", "Choose a new project folder; to update a folder project, open its "
                                          "Project.vecto and save it")
                  : std::nullopt;
  }
  if (exists && !std::filesystem::is_regular_file(status))
    return refuse("invalid_path", "The path names something other than a regular file");
  if (use == DocumentPathUse::open)
    return exists ? std::nullopt : refuse("not_found", "The document file does not exist");
  if (!std::filesystem::is_directory(path.parent_path(), error))
    return refuse("invalid_path", "The destination folder does not exist");
  if (exists && !overwrite) return refuse("file_exists", "The destination exists; pass overwrite explicitly");
  return std::nullopt;
}

}  // namespace vecto::core
