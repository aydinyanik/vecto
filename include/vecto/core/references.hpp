#pragma once
#include "vecto/core/document.hpp"
#include "vecto/core/sound_audio.hpp"
#include "vecto/core/alembic_intent.hpp"
#include "vecto/core/linked_font.hpp"
#include <filesystem>

namespace vecto::core {
struct ExternalReference final {
  std::string key, name, locator, digest, details;
  ReferenceKind kind{};
  bool relative_path{true}, mixed_path_mode{};
  std::vector<ReferenceUse> uses;
};
struct ReferencePathEdit final {
  ReferenceUse use;
  std::string locator; // Always a resolved, absolute session locator.
  bool relative_path{true};
};
struct ReferenceChanges final {
  std::vector<ImageIntent> images;
  std::vector<std::pair<Uuid, AlembicReferenceIntent>> alembic;
  std::vector<std::pair<Uuid, PreparedSoundAudio>> audio;
  std::vector<std::pair<ReferenceUse, LinkedFont>> fonts;
};
// Inventory is pure document traversal: includes hidden and disabled owners.
[[nodiscard]] std::vector<ExternalReference> external_references(const Document&);
[[nodiscard]] ReferenceOrganization resolved_reference_organization(const Document&, const std::vector<ExternalReference>&);
[[nodiscard]] ReferencePathEdit reference_path_edit(const Document&, const ReferenceUse&);
[[nodiscard]] std::vector<std::pair<std::string, std::string>> reference_font_requests(const Document&, const TextIntent&);
[[nodiscard]] ActionResult replace_reference_fonts(Document&, const std::vector<ReferenceUse>&, const std::string& family);
[[nodiscard]] std::filesystem::path reference_file_path(std::string_view utf8);
[[nodiscard]] std::string reference_utf8_path(const std::filesystem::path&);
[[nodiscard]] std::string stored_reference_path(std::string_view locator, bool relative,
                                               const std::filesystem::path& document_path);
[[nodiscard]] std::string resolve_reference_path(std::string_view input, const std::filesystem::path& document_path);
// Path-only changes preserve accepted bytes and resource identity.
[[nodiscard]] ActionResult edit_reference_paths(Document&, const std::vector<ReferencePathEdit>&);
} // namespace vecto::core
