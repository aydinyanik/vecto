#pragma once
// Motion commands: key procedures and motion connections, motion profiles, motion bakes, motion
// audition and the motion path display range.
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

// Owned by Editor as `motion`; borrows the owning Editor, which outlives it.
class MotionCommands final {
 public:
  explicit MotionCommands(EditorCore& editor) noexcept : editor_(editor) {}
  MotionCommands(const MotionCommands&) = delete;
  MotionCommands& operator=(const MotionCommands&) = delete;
  ActionResult set_selected_key_procedure(std::optional<AnimationProcedure>,
      MotionKeySide side = MotionKeySide::selected_intervals);
  // Replace whole-interval easing; null selects Linear and removes both endpoint profiles.
  ActionResult set_selected_curve_preset(std::optional<AnimationProcedure>);
  ActionResult clear_selected_dormant_motion();
  ActionResult stream_key_procedure(TrackKeyRef, AnimationProcedure, bool departure = false);
  ActionResult stream_motion_connection(TrackKeyRef, AnimationMotionConnection);
  struct MotionProfileEdit {
    TrackKeyRef ref;
    bool departure{};
    std::optional<AnimationProcedure> procedure;
    std::optional<AnimationMotionConnection> connection;
  };
  ActionResult stream_motion_profiles(const std::vector<MotionProfileEdit>&);
  // Baseline-relative world-space translation of selected position keys; times stay fixed.
  ActionResult stream_position_key_offset(Point world_offset);
  [[nodiscard]] MotionBakeRequest make_motion_bake_request(std::vector<TrackKeyRef> intervals, bool feature_aware = false);
  ActionResult commit_motion_bake(MotionBakeResult&&);
  ActionResult begin_motion_audition(std::optional<AnimationProcedure>, MotionKeySide);
  bool tick_motion_audition(double elapsed_seconds);
  void end_motion_audition();
  [[nodiscard]] bool motion_audition_active() const noexcept;
  [[nodiscard]] std::weak_ptr<MotionAuditionState> motion_audition_lifetime() const noexcept;
  [[nodiscard]] const Document& animation_display_document() const noexcept;
  [[nodiscard]] std::optional<MotionPathRange> motion_path_range() const noexcept;
  ActionResult set_motion_path_range(std::optional<MotionPathRange> range);
 private:
  friend class Editor;
  friend class EditorCore;
  EditorCore& editor_;
};

}  // namespace vecto::core
