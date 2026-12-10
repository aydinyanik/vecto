#pragma once
// Alignment commands: align, distribute, selection transforms and the selection pivot.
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

// Owned by Editor as `alignment`; borrows the owning Editor, which outlives it.
class AlignmentCommands final {
 public:
  explicit AlignmentCommands(EditorCore& editor) noexcept : editor_(editor) {}
  AlignmentCommands(const AlignmentCommands&) = delete;
  AlignmentCommands& operator=(const AlignmentCommands&) = delete;
  ActionResult stream_alignment(AlignmentEdge edge, AlignmentReference reference);
  ActionResult stream_distribution(DistributionKind kind);
  ActionResult stream_selection_transform(SelectionTransformOperation operation);
  // Per-object origin commands and reversible previews; presets are not persistent modes.
  [[nodiscard]] bool can_set_selection_pivot(GeneratedMemberAnchor location) const;
  ActionResult stream_selection_pivot(GeneratedMemberAnchor location);
  ActionResult set_selection_pivot(GeneratedMemberAnchor location);
 private:
  friend class Editor;
  friend class EditorCore;
  [[nodiscard]] ActionResult apply_alignment_deltas(
      const std::vector<Uuid>& roots, const std::vector<Point>& world_deltas);
  EditorCore& editor_;
};

}  // namespace vecto::core
