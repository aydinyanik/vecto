#pragma once
// Editorial commands: importing editorial timelines, clip timing and video retime modes.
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

// Owned by Editor as `editorial`; borrows the owning Editor, which outlives it.
class EditorialCommands final {
 public:
  explicit EditorialCommands(EditorCore& editor) noexcept : editor_(editor) {}
  EditorialCommands(const EditorialCommands&) = delete;
  EditorialCommands& operator=(const EditorialCommands&) = delete;
  ActionResult import_editorial(PreparedEditorialImport);
  ActionResult stream_clip_timing(const std::vector<ClipTimingEdit>&);
  // Base (unkeyed) Retime Mode change for the selected clips, one history step.
  // Entering Time Remap without a Source Time curve adds identity keys.
  ActionResult set_video_retime_mode(VideoRetimeMode mode);
 private:
  friend class Editor;
  friend class EditorCore;
  EditorCore& editor_;
};

}  // namespace vecto::core
