#include "vecto/core/asset_library_edit.hpp"
#include <algorithm>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace vecto::core {
std::vector<AssetLibraryEdit::Stamp> AssetLibraryEdit::stamp(const std::filesystem::path& directory) {
  if (!std::filesystem::is_directory(directory)) throw std::runtime_error("The library revision is unavailable");
  std::vector<Stamp> result;
  for (const auto& entry : std::filesystem::recursive_directory_iterator(directory)) {
    if (entry.is_symlink()) throw std::runtime_error("Library revision contains an unexpected link");
    if (!entry.is_regular_file()) continue;
    Stamp value{entry.path().lexically_relative(directory), entry.file_size(), entry.last_write_time(), {}};
    if (value.file == "revision.info") {
      std::ifstream input(entry.path()); std::getline(input, value.revision);
      if (value.revision.empty()) throw std::runtime_error("The library revision is invalid");
    }
    result.push_back(std::move(value));
  }
  std::ranges::sort(result, {}, &Stamp::file);
  return result;
}
AssetLibraryEdit::AssetLibraryEdit(std::filesystem::path prepared, std::filesystem::path published)
    : prepared_(std::move(prepared)), published_(std::move(published)), expected_(stamp(prepared_)) {}
AssetLibraryEdit::~AssetLibraryEdit() {
  try { if (std::filesystem::exists(prepared_) && stamp(prepared_) == expected_) std::filesystem::remove_all(prepared_); }
  catch (...) {} // Never remove an entry modified by another writer.
}
ActionResult AssetLibraryEdit::replay(bool publish) const {
  try {
    const auto& from = publish ? prepared_ : published_;
    const auto& to = publish ? published_ : prepared_;
    if (std::filesystem::exists(to) || stamp(from) != expected_)
      return {false, "This library entry has changed; undo/redo cannot overwrite its newer revision"};
    std::filesystem::rename(from, to);
    return {true, {}};
  } catch (const std::exception& error) { return {false, error.what()}; }
}
}  // namespace vecto::core
