#include "keyframe_notice_policy.hpp"

namespace vecto::ui::windows {

bool KeyframeNoticePolicy::consume(std::uint64_t session,
             const std::optional<core::KeyframeCommitFeedback>& event, bool available) {
  if (session_ != session || !event) {
    session_ = session;
    seen_revision_ = 0;
    notified_owners_.clear();
  }
  if (!event || seen_revision_ == event->revision) return false;
  seen_revision_ = event->revision;
  if (!available || event->moved_owners.empty()) return false;
  if (!notified_owners_.empty()) {
    if (std::ranges::any_of(event->moved_owners, [&](const core::Uuid& owner) {
          return std::ranges::find(notified_owners_, owner) != notified_owners_.end();
        })) return false;
    if (event->previous_inserted_at &&
        event->inserted_at - *event->previous_inserted_at < std::chrono::minutes(2)) return false;
  }
  notified_owners_ = event->moved_owners;
  return true;
}

}  // namespace vecto::ui::windows
