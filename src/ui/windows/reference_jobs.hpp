#pragma once
#include "image_link_job.hpp"
#include "vecto/core/references.hpp"
#include <functional>
#include <map>
#include <set>

namespace vecto::ui::windows {
enum class ReferenceState { available, missing, changed, loading, error, substituted };
struct ReferenceHealth {
  ReferenceState state{ReferenceState::loading};
  std::string message, stamp;
};
using ReferenceHealthMap = std::map<std::string, ReferenceHealth>;
struct ReferenceMatch {
  core::ExternalReference reference;
  std::vector<std::string> candidates;
  bool exact{};
};
struct ReferenceJobResult {
  core::ReferenceChanges changes;
  ImageLinkJob::Cache pixels;
  ReferenceHealthMap health;
  std::vector<ReferenceMatch> matches;
  std::vector<core::ReferencePathEdit> data_edits;  // Data Source relinks (not prepared on the worker).
  std::string error, collected_folder;
  bool cancelled{};
};
class ReferenceJob final {
 public:
  using Work = std::function<ReferenceJobResult(std::stop_token)>;
  void start(Work work);
  void cancel() { worker_.request_stop(); }
  std::optional<ReferenceJobResult> take();
 private:
  std::mutex mutex_;
  std::optional<ReferenceJobResult> result_;
  std::jthread worker_;
};
using ReferenceFontResources = std::map<std::string, core::TextFontResources>; // Owner UUID -> accepted bytes.
[[nodiscard]] ReferenceFontResources complete_reference_fonts(const core::Document&, ReferenceFontResources, std::stop_token);
[[nodiscard]] ReferenceJobResult prepare_references(const core::Document&, const std::vector<core::ReferencePathEdit>&,
                                                    bool accept, std::stop_token);
[[nodiscard]] ReferenceJobResult scan_references(const core::Document&, const std::vector<core::ExternalReference>&,
    const ReferenceHealthMap&, const std::set<std::string>& families, const ReferenceFontResources&, std::stop_token);
[[nodiscard]] ReferenceJobResult find_references(const core::Document&, const std::vector<core::ExternalReference>&,
                                                const std::filesystem::path& folder, std::stop_token);
[[nodiscard]] ReferenceJobResult collect_references(const core::Document&, const std::filesystem::path& folder,
                                                   const ReferenceFontResources&, std::stop_token);
[[nodiscard]] std::vector<std::filesystem::path> reference_files(const core::Document&, const core::ExternalReference&);
[[nodiscard]] std::string reference_digest(const core::Document&, const core::ExternalReference&, std::stop_token);
[[nodiscard]] std::string reference_sha256(const std::filesystem::path&, std::stop_token);
[[nodiscard]] core::LinkedFont reference_font(std::string locator, const core::ReferenceUse&, bool relative,
                                            std::stop_token);
} // namespace vecto::ui::windows
