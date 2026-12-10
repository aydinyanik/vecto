#pragma once
// Tool mode commands: the canvas widget and resize modes and Move Select.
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

// Owned by Editor as `tools`; borrows the owning Editor, which outlives it.
class ToolCommands final {
 public:
  explicit ToolCommands(EditorCore& editor) noexcept : editor_(editor) {}
  ToolCommands(const ToolCommands&) = delete;
  ToolCommands& operator=(const ToolCommands&) = delete;
  ActionResult activate_or_toggle_move_select();
  [[nodiscard]] bool move_select_active() const noexcept;
  void set_canvas_resize_mode(CanvasResizeMode mode) noexcept;
  [[nodiscard]] CanvasResizeMode canvas_resize_mode() const noexcept;
  void set_canvas_widget_mode(CanvasWidgetMode mode) noexcept;
  [[nodiscard]] CanvasWidgetMode widget_mode() const noexcept;
  // Keep Children in Place: Move, Rotate and Scale gestures leave the unselected children of the
  // transformed objects at their world placement (their local transforms compensate).
  void set_keep_children_in_place(bool keep) noexcept;
  [[nodiscard]] bool keep_children_in_place() const noexcept;
  // Called by a canvas Move/Rotate/Scale gesture right after its transaction begins: with the
  // option on, records the children to hold. Does nothing when the option is off.
  void hold_children_for_gesture();
 private:
  friend class Editor;
  friend class EditorCore;
  EditorCore& editor_;
};

}  // namespace vecto::core
