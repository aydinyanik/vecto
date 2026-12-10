#pragma once
// Reference commands: linked file paths, reference changes, font replacement and organizing references.
#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/tool_session.hpp"
#include "vecto/core/timeline_session.hpp"
#include "vecto/core/pixel_selection.hpp"
#include "vecto/core/motion_audition.hpp"
#include "vecto/core/motion_path_range.hpp"
#include "vecto/core/keyframe_commit_feedback.hpp"
#include "vecto/core/visibility_ranges.hpp"
#include "vecto/core/editorial.hpp"
#include "vecto/core/document_codec.hpp"
#include "vecto/core/references.hpp"
#include "vecto/core/shape_builder.hpp"
#include "vecto/geometry/pencil_fit.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace vecto::core {

// Owned by Editor as `references`; borrows the owning Editor, which outlives it.
class ReferenceCommands final {
 public:
  explicit ReferenceCommands(EditorCore& editor) noexcept : editor_(editor) {}
  ReferenceCommands(const ReferenceCommands&) = delete;
  ReferenceCommands& operator=(const ReferenceCommands&) = delete;
  [[nodiscard]] std::filesystem::path document_path() const;
  ActionResult change_reference_paths(const std::vector<ReferencePathEdit>&, std::string label);
  ActionResult apply_reference_changes(ReferenceChanges, std::string label, bool restore = false);
  ActionResult replace_reference_font(const std::vector<ReferenceUse>&, const std::string& family);
  ActionResult organize_references(ReferenceOrganization, std::string label);
 private:
  friend class Editor;
  friend class EditorCore;
  EditorCore& editor_;
};

}  // namespace vecto::core
