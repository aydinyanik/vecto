#pragma once
// Style tag commands: adding, moving, copying, linking, unlinking, deleting and enabling Style tags.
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

// Owned by Editor as `styles`; borrows the owning Editor, which outlives it.
class StyleCommands final {
 public:
  explicit StyleCommands(EditorCore& editor) noexcept : editor_(editor) {}
  StyleCommands(const StyleCommands&) = delete;
  StyleCommands& operator=(const StyleCommands&) = delete;
  ActionResult set_style_tag_enabled(const Uuid& tag, bool enabled);
  ActionResult delete_style_tag(const Uuid& tag);
  ActionResult make_style_unique(const Uuid& tag);
  ActionResult link_style_tag(const Uuid& tag, const Uuid& owner,
                              std::size_t index = static_cast<std::size_t>(-1));
  ActionResult copy_style_tag(const Uuid& tag, const Uuid& owner,
                              std::size_t index = static_cast<std::size_t>(-1));
  ActionResult move_style_tag(const Uuid& tag, const Uuid& owner,
                              std::size_t index);
  ActionResult add_style_tag(const Uuid& owner,
                             std::size_t index = static_cast<std::size_t>(-1));
 private:
  friend class Editor;
  friend class EditorCore;
  EditorCore& editor_;
};

}  // namespace vecto::core
