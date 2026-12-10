#pragma once
// Point Selection tag commands: creating, renaming, deleting and editing point tags and storing or
// restoring point selections.
#include "vecto/core/editor_types.hpp"
#include "vecto/core/document.hpp"
#include "vecto/core/evaluator.hpp"
#include "vecto/core/tool_session.hpp"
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

// Owned by Editor as `point_tags`; borrows the owning Editor, which outlives it.
class PointTagCommands final {
 public:
  explicit PointTagCommands(EditorCore& editor) noexcept : editor_(editor) {}
  PointTagCommands(const PointTagCommands&) = delete;
  PointTagCommands& operator=(const PointTagCommands&) = delete;
  ActionResult restore_point_selection_from_tag();
  ActionResult store_point_selection_in_tag();
  ActionResult edit_point_tag_members(PointMembershipAction action,
                                      std::span<const Uuid> anchors = {});
  ActionResult delete_point_selection_tag();
  ActionResult rename_point_selection_tag(std::string name);
  ActionResult create_point_selection_tag(std::string name = "Point Selection");
  ActionResult set_point_tag_editing(bool enabled);
  ActionResult select_point_selection_tag(std::optional<PointSelectionTagRef> tag);
  [[nodiscard]] bool point_tag_editing() const noexcept;
  [[nodiscard]] const std::optional<PointSelectionTagRef>& selected_point_selection_tag() const noexcept;
  [[nodiscard]] const PointSelectionTag* active_point_selection_tag() const noexcept;
 private:
  friend class Editor;
  friend class EditorCore;
  ActionResult commit_point_selection_tags(std::vector<PointSelectionTag> tags,
                                           std::string label);
  EditorCore& editor_;
};

}  // namespace vecto::core
