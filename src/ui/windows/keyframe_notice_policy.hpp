#pragma once

#include "vecto/core/keyframe_commit_feedback.hpp"
#include <algorithm>

namespace vecto::ui::windows {

// Session-only suppression. Commit timestamps include even suppressed/manual/
// Auto Key insertions; preview edits and existing-key updates never reset the gap.
class KeyframeNoticePolicy final {
 public:
  bool consume(std::uint64_t session,
               const std::optional<core::KeyframeCommitFeedback>& event, bool available);

 private:
  std::uint64_t session_{};
  std::uint64_t seen_revision_{};
  std::vector<core::Uuid> notified_owners_;
};

}  // namespace vecto::ui::windows
