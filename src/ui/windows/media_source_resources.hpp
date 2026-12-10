#pragma once
#include "vecto/core/document_value_types.hpp"
#include <filesystem>
#include <memory>
#include <stop_token>
#include <vector>

namespace vecto::core { class Document; struct ImageIntent; }
namespace vecto::ui::windows {
// Checked streaming copy shared with reference collection.
void copy_reference_source(const std::filesystem::path& source, const std::filesystem::path& target, std::stop_token);
struct MediaResourceRequest final {
  std::filesystem::path directory;
  std::vector<core::Uuid> targets;
};
// Only sources bound to Path controls become document-owned copies.
[[nodiscard]] MediaResourceRequest path_media_resources(const core::Document&, const std::vector<core::Uuid>&);
// Failed/cancelled preparations remove their private directory. Successful commits
// retain it alongside the existing native-asset document resources, including undo.
class MediaSourceResources final {
 public:
  explicit MediaSourceResources(std::filesystem::path);
  ~MediaSourceResources();
  MediaSourceResources(const MediaSourceResources&) = delete;
  MediaSourceResources& operator=(const MediaSourceResources&) = delete;
  void retain() noexcept { retained_ = true; }
  void prepare(std::vector<core::ImageIntent>&, const std::vector<core::Uuid>& targets, std::stop_token);
 private:
  std::filesystem::path directory_;
  bool retained_{};
};
}  // namespace vecto::ui::windows
