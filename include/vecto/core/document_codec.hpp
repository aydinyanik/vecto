#pragma once

#include "vecto/core/action_result.hpp"
#include "vecto/core/color.hpp"
#include "vecto/core/document_view_settings.hpp"
#include "vecto/core/icc_profile_resource.hpp"

#include <filesystem>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>

namespace vecto::core {
class Document;
class FrameDocument;

// Preserve detects an existing folder manifest; new paths default to a STORE ZIP.
enum class ProjectStorage { preserve, single_file, folder };

// Authoritative document I/O does not depend on an Editor session.
class DocumentCodec final {
 public:
  [[nodiscard]] static std::string encode(const Document& document,
                                         const DocumentViewSettings& view_settings = {});
  // Stream the encode() text without retaining it (reference scans: unrendered_objects.cpp).
  static void encode(std::ostream& stream, const Document& document) { encode_to(stream, document, {}); }
  // Count serialized intent without retaining its JSON. Stops at the caller's limit.
  [[nodiscard]] static std::size_t encoded_size(const Document&, std::size_t limit);
  // Sampled frames are evaluation snapshots, never persisted.
  static std::string encode(const FrameDocument&) = delete;
  [[nodiscard]] static ActionResult decode(std::string_view text, Document& output,
                                          DocumentViewSettings* view_settings = nullptr);
  // `thumbnail` (PNG bytes, optional) is stored as the project's Thumbnail.png for
  // Explorer and file browsers; it is never read back into the document.
  [[nodiscard]] static ActionResult write_atomic(const std::filesystem::path& path,
                                                 const Document& document,
                                                 const DocumentViewSettings& view_settings = {},
                                                 ProjectStorage storage = ProjectStorage::preserve,
                                                 std::string_view thumbnail = {});
  [[nodiscard]] static ActionResult read(const std::filesystem::path& path,
                                         Document& output,
                                         DocumentViewSettings* view_settings = nullptr);
  // How an existing project file is stored (folder: a .vectoproject manifest, else
  // single_file); nullopt when it cannot be opened. Never preserve.
  [[nodiscard]] static std::optional<ProjectStorage> stored_storage(const std::filesystem::path& path);
  // Assign/Convert: re-decodes every persisted authored color, including
  // animation keys, through color_to_profile and makes `profile` the editing
  // profile. `document` is unchanged on failure.
  [[nodiscard]] static ActionResult change_color_profile(Document& document, ColorProfile profile,
                                                         ColorProfileChange change);
  // ICC-008 CMYK Convert: re-decodes every persisted CMYK color, including animation
  // keys, from the current CMYK profile to `profile` through their registered
  // converters (the uncalibrated fallback where one is unresolved) and makes
  // `profile` the document CMYK profile. Other encodings are unchanged.
  [[nodiscard]] static ActionResult convert_cmyk_profile(Document& document, IccProfileRef profile);
 private:
  static void encode_to(std::ostream&, const Document&, const DocumentViewSettings&);
};
}  // namespace vecto::core
